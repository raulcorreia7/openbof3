"""Checkpoint, audio, capture, DiffOracle, and parity-run validators."""

import argparse
import hashlib
import json
import math
import struct
import sys
import wave
import zlib
from pathlib import Path
from typing import Any

from .png import compare_pngs
from .runners import (
    PARITY_SCENARIOS,
    resolve_decomp_reference_config,
    run_decomp_reference,
    run_openbof,
    run_reference,
)

DEFAULT_ORACLE_EXACT_KEYS: tuple[str, ...] = (
    "rng_state",
    "rng_calls",
    "rng",
    "scene_mode",
    "area",
    "scene",
    "step",
    "action",
    "flags_crc",
    "party_hp",
    "party_ap",
    "party_xp",
    "inv_crc",
    "damage_log",
    "boss_id",
    "boss_phase",
    "plchar_id",
    "save_slot",
    "save_crc",
)
DEFAULT_ORACLE_FLOAT_KEYS: tuple[str, ...] = ("x", "y", "z", "camera_yaw")
_UNIT_KEYS: tuple[str, ...] = ("units", "position_unit", "angle_unit")
_FALLBACK_SOURCES: frozenset[str] = frozenset(
    {"fallback", "synthetic", "seed_xor_tick"}
)


def _is_non_bool_int(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _is_finite_number(value: Any) -> bool:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return False
    return math.isfinite(float(value))


def _strict_values_equal(left: Any, right: Any) -> bool:
    if isinstance(left, bool) != isinstance(right, bool):
        return False
    if isinstance(left, list) and isinstance(right, list):
        return len(left) == len(right) and all(
            _strict_values_equal(a, b) for a, b in zip(left, right)
        )
    if isinstance(left, dict) and isinstance(right, dict):
        if left.keys() != right.keys():
            return False
        return all(_strict_values_equal(left[k], right[k]) for k in left)
    return bool(left == right)


def _find_non_finite(value: Any, path: str) -> tuple[str, Any] | None:
    if isinstance(value, float) and not math.isfinite(value):
        return path, value
    if isinstance(value, list):
        for idx, item in enumerate(value):
            found = _find_non_finite(item, f"{path}[{idx}]")
            if found is not None:
                return found
    elif isinstance(value, dict):
        for key, item in value.items():
            found = _find_non_finite(item, f"{path}.{key}" if path else str(key))
            if found is not None:
                return found
    return None


def _row_action(
    ref_row: dict[str, Any] | None, cand_row: dict[str, Any] | None = None
) -> str | None:
    for row in (ref_row, cand_row):
        if not isinstance(row, dict):
            continue
        for key in ("action", "scene_mode", "area"):
            val = row.get(key)
            if isinstance(val, str) and val.strip():
                return val.strip()
    return None


def _make_mismatch(
    *,
    tick: int | None,
    action: str | None,
    field: str,
    reference_value: Any,
    candidate_value: Any,
    reason: str | None = None,
    diff: float | None = None,
) -> dict[str, Any]:
    entry: dict[str, Any] = {
        "tick": tick,
        "action": action,
        "field": field,
        "reference_value": reference_value,
        "candidate_value": candidate_value,
        "expected": reference_value,
        "actual": candidate_value,
    }
    if reason is not None:
        entry["reason"] = reason
    if diff is not None:
        entry["diff"] = diff
    return entry


def _is_truthy_fallback_flag(value: Any) -> bool:
    if isinstance(value, bool):
        return value
    if isinstance(value, (int, float)):
        return value != 0
    if isinstance(value, str):
        return value.strip().lower() in {"true", "1", "yes", "fallback", "synthetic"}
    return False


def _detect_fallback_marker(row: dict[str, Any]) -> tuple[str, Any] | None:
    if "fallback" in row and _is_truthy_fallback_flag(row["fallback"]):
        return "fallback", row["fallback"]
    if "synthetic" in row and _is_truthy_fallback_flag(row["synthetic"]):
        return "synthetic", row["synthetic"]
    for key in ("source", "rng_source"):
        val = row.get(key)
        if isinstance(val, str) and val.strip().lower() in _FALLBACK_SOURCES:
            return key, val
    prov = row.get("provenance")
    if isinstance(prov, str) and prov.strip().lower() in _FALLBACK_SOURCES:
        return "provenance", prov
    if (
        "physics_hash" in row
        and "body_y" in row
        and "scene_mode" not in row
        and not ("scene" in row and "area" in row)
    ):
        return "fallback", "headless_physics_fallback"
    return None


def _is_valid_provenance(value: Any) -> bool:
    if isinstance(value, str):
        stripped = value.strip()
        return bool(stripped) and stripped.lower() not in _FALLBACK_SOURCES
    if isinstance(value, dict):
        if not value:
            return False
        src = value.get("source")
        if isinstance(src, str) and src.strip().lower() in _FALLBACK_SOURCES:
            return False
        return not _is_truthy_fallback_flag(value.get("fallback", False))
    return False


def _canonical_provenance_key(value: Any) -> str:
    if isinstance(value, str):
        return value.strip()
    return json.dumps(value, sort_keys=True, separators=(",", ":"))


def _validate_meta(meta: dict[str, Any] | None, side: str) -> dict[str, Any] | None:
    if meta is None:
        return None
    if not isinstance(meta, dict):
        return _make_mismatch(
            tick=None,
            action=None,
            field="provenance",
            reference_value=meta if side == "reference" else None,
            candidate_value=meta if side == "candidate" else None,
            reason=f"{side} metadata must be a mapping",
        )
    marker = _detect_fallback_marker(meta)
    if marker is not None:
        key, val = marker
        return _make_mismatch(
            tick=None,
            action=None,
            field=key,
            reference_value=val if side == "reference" else None,
            candidate_value=val if side == "candidate" else None,
            reason=f"synthetic fallback metadata rejected in {side} trace",
        )
    return None


def _validate_single_row(
    row: Any,
    idx: int,
    side: str,
    prev_tick: int | None,
    float_keys: tuple[str, ...],
) -> tuple[int | None, dict[str, Any] | None]:
    def fail(
        field: str,
        value: Any,
        reason: str,
        tick_val: int | None = None,
        action_val: str | None = None,
    ) -> tuple[None, dict[str, Any]]:
        return None, _make_mismatch(
            tick=tick_val,
            action=action_val,
            field=field,
            reference_value=value if side == "reference" else None,
            candidate_value=value if side == "candidate" else None,
            reason=reason,
        )

    if not isinstance(row, dict):
        return fail("row", row, f"{side} row {idx} must be a JSON object", idx, None)

    action = _row_action(row)
    raw_tick = row.get("tick")
    tick_valid = _is_non_bool_int(raw_tick) and raw_tick >= 0
    tick_for_err = raw_tick if tick_valid else idx

    marker = _detect_fallback_marker(row)
    if marker is not None:
        key, val = marker
        return fail(
            key,
            val,
            f"synthetic fallback row rejected in {side} trace",
            tick_for_err,
            action,
        )

    if not tick_valid:
        return fail(
            "tick",
            raw_tick,
            f"missing or invalid mandatory field 'tick' in {side} trace row {idx}",
            idx,
            action,
        )
    tick = int(raw_tick)
    if prev_tick is not None and tick <= prev_tick:
        return fail(
            "tick",
            tick,
            f"non-increasing or duplicate tick ID in {side} trace ({tick} <= {prev_tick})",
            tick,
            action,
        )

    has_rng_state = "rng_state" in row
    has_rng_calls = "rng_calls" in row
    has_legacy_rng = "rng" in row
    if not (has_rng_state or has_rng_calls or has_legacy_rng):
        return fail(
            "rng_state",
            None,
            f"missing mandatory RNG field ('rng_state' / 'rng_calls') in {side} trace",
            tick,
            action,
        )
    if has_rng_state and not _is_non_bool_int(row["rng_state"]):
        return fail(
            "rng_state",
            row["rng_state"],
            f"invalid 'rng_state' in {side} trace",
            tick,
            action,
        )
    if has_rng_calls and (
        not _is_non_bool_int(row["rng_calls"]) or int(row["rng_calls"]) < 0
    ):
        return fail(
            "rng_calls",
            row["rng_calls"],
            f"invalid 'rng_calls' in {side} trace",
            tick,
            action,
        )
    if has_legacy_rng and not _is_non_bool_int(row["rng"]):
        return fail(
            "rng",
            row["rng"],
            f"invalid 'rng' in {side} trace",
            tick,
            action,
        )

    scene_mode = row.get("scene_mode")
    has_scene_mode = isinstance(scene_mode, str) and bool(scene_mode.strip())
    has_legacy_scene = (
        "scene" in row
        and (
            _is_non_bool_int(row["scene"])
            or (isinstance(row["scene"], str) and bool(row["scene"].strip()))
        )
        and isinstance(row.get("area"), str)
        and bool(row["area"].strip())
    )
    if not (has_scene_mode or has_legacy_scene):
        return fail(
            "scene_mode",
            scene_mode,
            f"missing or invalid mandatory field 'scene_mode' in {side} trace",
            tick,
            action,
        )

    for fkey in float_keys:
        if fkey in row and not _is_finite_number(row[fkey]):
            return fail(
                fkey,
                row[fkey],
                f"non-finite or non-numeric value for '{fkey}' in {side} trace",
                tick,
                action,
            )

    non_finite = _find_non_finite(row, "")
    if non_finite is not None:
        bad_path, bad_val = non_finite
        return fail(
            bad_path,
            bad_val,
            f"non-finite numeric value for '{bad_path}' in {side} trace",
            tick,
            action,
        )

    return tick, None


def _validate_trace_rows(
    frames: list[dict[str, Any]],
    meta: dict[str, Any] | None,
    side: str,
    float_keys: tuple[str, ...],
) -> tuple[dict[int, dict[str, Any]], Any, dict[str, Any] | None]:
    meta_err = _validate_meta(meta, side)
    if meta_err is not None:
        return {}, None, meta_err

    by_tick: dict[int, dict[str, Any]] = {}
    prev_tick: int | None = None
    rng_pairs: list[tuple[int, int, str | None]] = []
    row_provs: list[tuple[int, Any]] = []
    meta_prov = meta.get("provenance") if isinstance(meta, dict) else None
    if meta_prov is not None and not _is_valid_provenance(meta_prov):
        return (
            {},
            None,
            _make_mismatch(
                tick=None,
                action=None,
                field="provenance",
                reference_value=meta_prov if side == "reference" else None,
                candidate_value=meta_prov if side == "candidate" else None,
                reason=f"invalid provenance in {side} metadata",
            ),
        )

    for idx, row in enumerate(frames):
        tick, err = _validate_single_row(row, idx, side, prev_tick, float_keys)
        if err is not None:
            return {}, None, err
        assert tick is not None
        prev_tick = tick
        by_tick[tick] = row

        rng_val = row.get("rng_state", row.get("rng"))
        if _is_non_bool_int(rng_val):
            rng_pairs.append((tick, int(rng_val), _row_action(row)))

        if "provenance" in row:
            prov = row["provenance"]
            if not _is_valid_provenance(prov):
                return (
                    {},
                    None,
                    _make_mismatch(
                        tick=tick,
                        action=_row_action(row),
                        field="provenance",
                        reference_value=prov if side == "reference" else None,
                        candidate_value=prov if side == "candidate" else None,
                        reason=f"invalid row provenance in {side} trace",
                    ),
                )
            row_provs.append((tick, prov))
        elif meta_prov is None:
            return (
                {},
                None,
                _make_mismatch(
                    tick=tick,
                    action=_row_action(row),
                    field="provenance",
                    reference_value=None,
                    candidate_value=None,
                    reason=f"missing mandatory provenance in {side} trace row and metadata",
                ),
            )

    if len(rng_pairs) >= 2:
        xors = {rng_val ^ tick for tick, rng_val, _ in rng_pairs}
        if len(xors) == 1:
            first_tick, first_rng, first_action = rng_pairs[0]
            return (
                {},
                None,
                _make_mismatch(
                    tick=first_tick,
                    action=first_action,
                    field="rng_state",
                    reference_value=first_rng if side == "reference" else None,
                    candidate_value=first_rng if side == "candidate" else None,
                    reason=f"synthetic seed ^ tick RNG fallback detected in {side} trace",
                ),
            )

    explicit_seed = meta.get("seed") if isinstance(meta, dict) else None
    if explicit_seed is None and frames and isinstance(frames[0], dict):
        explicit_seed = frames[0].get("seed")
    if (
        _is_non_bool_int(explicit_seed)
        and rng_pairs
        and any(tick > 0 for tick, _, _ in rng_pairs)
        and all(
            rng_val == (int(explicit_seed) ^ tick) for tick, rng_val, _ in rng_pairs
        )
    ):
        first_tick, first_rng, first_action = rng_pairs[0]
        return (
            {},
            None,
            _make_mismatch(
                tick=first_tick,
                action=first_action,
                field="rng_state",
                reference_value=first_rng if side == "reference" else None,
                candidate_value=first_rng if side == "candidate" else None,
                reason=f"synthetic seed ^ tick RNG fallback detected in {side} trace",
            ),
        )

    if row_provs:
        first_key = _canonical_provenance_key(row_provs[0][1])
        for tick, prov in row_provs[1:]:
            if _canonical_provenance_key(prov) != first_key:
                return (
                    {},
                    None,
                    _make_mismatch(
                        tick=tick,
                        action=_row_action(by_tick[tick]),
                        field="provenance",
                        reference_value=prov if side == "reference" else None,
                        candidate_value=prov if side == "candidate" else None,
                        reason=f"inconsistent provenance within {side} trace",
                    ),
                )

    resolved_prov = meta_prov if meta_prov is not None else row_provs[0][1]
    return by_tick, resolved_prov, None


def _check_unit_agreement(
    ref_obj: dict[str, Any] | None,
    cand_obj: dict[str, Any] | None,
    *,
    tick: int | None,
    action: str | None,
) -> dict[str, Any] | None:
    ref_map = ref_obj or {}
    cand_map = cand_obj or {}
    for key in _UNIT_KEYS:
        if key not in ref_map and key not in cand_map:
            continue
        ref_val = ref_map.get(key)
        cand_val = cand_map.get(key)
        if (
            ref_val is None
            or cand_val is None
            or not _strict_values_equal(ref_val, cand_val)
        ):
            return _make_mismatch(
                tick=tick,
                action=action,
                field=key,
                reference_value=ref_val,
                candidate_value=cand_val,
                reason=f"unit mismatch for '{key}' between reference and candidate",
            )
    return None


def load_oracle_trace(path: Path) -> tuple[list[dict[str, Any]], dict[str, Any]]:
    """Load a JSONL oracle trace and optional trace metadata header."""
    rows: list[dict[str, Any]] = []
    meta: dict[str, Any] = {"trace_path": str(path.resolve())}
    text = path.read_text(encoding="utf-8")
    for line_no, raw in enumerate(text.splitlines(), 1):
        stripped = raw.strip()
        if not stripped:
            continue
        try:
            item = json.loads(stripped)
        except json.JSONDecodeError as error:
            raise ValueError(f"{path}:{line_no}: invalid JSONL: {error}") from error
        if not isinstance(item, dict):
            raise TypeError(f"{path}:{line_no}: expected JSON object")
        if not rows and ("trace_meta" in item or "meta" in item) and "tick" not in item:
            header = item.get("trace_meta", item.get("meta"))
            if not isinstance(header, dict):
                raise TypeError(f"{path}:{line_no}: trace metadata must be an object")
            meta.update(header)
            continue
        rows.append(item)
    return rows, meta


def check_scenario_coverage(
    frames: list[dict[str, Any]], scenario: str
) -> dict[str, Any]:
    """Verify an oracle trace exercises every required stage of a named parity scenario."""
    if scenario not in PARITY_SCENARIOS:
        raise ValueError(f"unknown parity scenario: {scenario}")
    expected_stages = list(PARITY_SCENARIOS[scenario]["stages"])
    observed_in_order: list[str] = []
    next_idx = 0
    for row in frames:
        if not isinstance(row, dict):
            continue
        tokens: set[str] = set()
        for key in ("stage", "scene_mode", "action", "area"):
            val = row.get(key)
            if isinstance(val, str) and val.strip():
                tokens.add(val.strip().lower())
        while next_idx < len(expected_stages):
            stage = expected_stages[next_idx]
            if any(stage == tok or stage in tok for tok in tokens):
                observed_in_order.append(stage)
                next_idx += 1
            else:
                break
    missing = expected_stages[next_idx:]
    return {
        "ok": not missing,
        "scenario": scenario,
        "expected_stages": expected_stages,
        "observed_stages": observed_in_order,
        "missing_stages": missing,
    }


class DiffOracle:
    """Anti-false-green differential oracle comparing reference and candidate traces."""

    def __init__(
        self,
        *,
        exact_keys: tuple[str, ...] = DEFAULT_ORACLE_EXACT_KEYS,
        float_keys: tuple[str, ...] = DEFAULT_ORACLE_FLOAT_KEYS,
        pos_eps: float = 0.01,
    ) -> None:
        if not _is_finite_number(pos_eps) or float(pos_eps) < 0.0:
            raise ValueError(
                f"pos_eps must be a finite non-negative number, got {pos_eps!r}"
            )
        self.exact_keys = exact_keys
        self.float_keys = float_keys
        self.pos_eps = float(pos_eps)

    def _result(
        self,
        *,
        mismatches: list[dict[str, Any]],
        compared_ticks: int,
        reference_ticks: int,
        candidate_ticks: int,
        reference_provenance: Any = None,
        candidate_provenance: Any = None,
    ) -> dict[str, Any]:
        first = mismatches[0] if mismatches else None
        return {
            "ok": not mismatches,
            "status": "PASS" if not mismatches else "FAIL",
            "compared_ticks": compared_ticks,
            "reference_ticks": reference_ticks,
            "candidate_ticks": candidate_ticks,
            "reference_provenance": reference_provenance,
            "candidate_provenance": candidate_provenance,
            "first_divergent_tick": first["tick"] if first else None,
            "first_divergence": (
                {
                    "tick": first["tick"],
                    "action": first["action"],
                    "field": first["field"],
                    "reference_value": first["reference_value"],
                    "candidate_value": first["candidate_value"],
                }
                if first
                else None
            ),
            "mismatches": mismatches,
        }

    def compare(
        self,
        reference_frames: list[dict[str, Any]],
        candidate_frames: list[dict[str, Any]],
        *,
        reference_meta: dict[str, Any] | None = None,
        candidate_meta: dict[str, Any] | None = None,
        self_determinism: bool = False,
    ) -> dict[str, Any]:
        """Compare per-tick oracle traces with strict anti-false-green checks."""
        ref_count = len(reference_frames)
        cand_count = len(candidate_frames)
        if ref_count == 0 or cand_count == 0:
            reason = (
                "empty reference and candidate traces"
                if ref_count == 0 and cand_count == 0
                else (
                    "empty reference trace"
                    if ref_count == 0
                    else "empty candidate trace"
                )
            )
            return self._result(
                mismatches=[
                    _make_mismatch(
                        tick=None,
                        action=None,
                        field="trace",
                        reference_value=ref_count,
                        candidate_value=cand_count,
                        reason=reason,
                    )
                ],
                compared_ticks=0,
                reference_ticks=ref_count,
                candidate_ticks=cand_count,
            )

        if reference_frames is candidate_frames:
            return self._result(
                mismatches=[
                    _make_mismatch(
                        tick=None,
                        action=None,
                        field="provenance",
                        reference_value="same_object",
                        candidate_value="same_object",
                        reason="refusing to compare a trace object against itself",
                    )
                ],
                compared_ticks=0,
                reference_ticks=ref_count,
                candidate_ticks=cand_count,
            )

        if (
            isinstance(reference_meta, dict)
            and isinstance(candidate_meta, dict)
            and reference_meta.get("trace_path")
            and candidate_meta.get("trace_path")
            and Path(str(reference_meta["trace_path"])).resolve()
            == Path(str(candidate_meta["trace_path"])).resolve()
        ):
            same_path = str(Path(str(reference_meta["trace_path"])).resolve())
            return self._result(
                mismatches=[
                    _make_mismatch(
                        tick=None,
                        action=None,
                        field="provenance",
                        reference_value=same_path,
                        candidate_value=same_path,
                        reason="refusing to compare a trace file against itself",
                    )
                ],
                compared_ticks=0,
                reference_ticks=ref_count,
                candidate_ticks=cand_count,
            )

        ref_by_tick, ref_prov, ref_err = _validate_trace_rows(
            reference_frames, reference_meta, "reference", self.float_keys
        )
        if ref_err is not None:
            return self._result(
                mismatches=[ref_err],
                compared_ticks=0,
                reference_ticks=ref_count,
                candidate_ticks=cand_count,
            )

        cand_by_tick, cand_prov, cand_err = _validate_trace_rows(
            candidate_frames, candidate_meta, "candidate", self.float_keys
        )
        if cand_err is not None:
            return self._result(
                mismatches=[cand_err],
                compared_ticks=0,
                reference_ticks=ref_count,
                candidate_ticks=cand_count,
                reference_provenance=ref_prov,
            )

        if not self_determinism and _canonical_provenance_key(
            ref_prov
        ) == _canonical_provenance_key(cand_prov):
            return self._result(
                mismatches=[
                    _make_mismatch(
                        tick=None,
                        action=None,
                        field="provenance",
                        reference_value=ref_prov,
                        candidate_value=cand_prov,
                        reason=(
                            "reference and candidate traces share identical provenance; "
                            "pass self_determinism=True only for explicit self-determinism tests"
                        ),
                    )
                ],
                compared_ticks=0,
                reference_ticks=ref_count,
                candidate_ticks=cand_count,
                reference_provenance=ref_prov,
                candidate_provenance=cand_prov,
            )

        meta_unit_err = _check_unit_agreement(
            reference_meta, candidate_meta, tick=None, action=None
        )
        if meta_unit_err is not None:
            return self._result(
                mismatches=[meta_unit_err],
                compared_ticks=0,
                reference_ticks=ref_count,
                candidate_ticks=cand_count,
                reference_provenance=ref_prov,
                candidate_provenance=cand_prov,
            )

        mismatches: list[dict[str, Any]] = []
        compared_ticks = 0
        for tick in sorted(set(ref_by_tick) | set(cand_by_tick)):
            ref = ref_by_tick.get(tick)
            cand = cand_by_tick.get(tick)
            if ref is None or cand is None:
                mismatches.append(
                    _make_mismatch(
                        tick=tick,
                        action=_row_action(ref, cand),
                        field="tick",
                        reference_value=tick if ref is not None else None,
                        candidate_value=tick if cand is not None else None,
                        reason="tick ID mismatch between reference and candidate traces",
                    )
                )
                break

            compared_ticks += 1
            action = _row_action(ref, cand)
            row_unit_err = _check_unit_agreement(ref, cand, tick=tick, action=action)
            if row_unit_err is not None:
                mismatches.append(row_unit_err)
                break

            for key in self.exact_keys:
                if key not in ref and key not in cand:
                    continue
                if (
                    key not in ref
                    or key not in cand
                    or not _strict_values_equal(ref.get(key), cand.get(key))
                ):
                    mismatches.append(
                        _make_mismatch(
                            tick=tick,
                            action=action,
                            field=key,
                            reference_value=ref.get(key),
                            candidate_value=cand.get(key),
                        )
                    )

            for key in self.float_keys:
                if key not in ref and key not in cand:
                    continue
                if key not in ref or key not in cand:
                    mismatches.append(
                        _make_mismatch(
                            tick=tick,
                            action=action,
                            field=key,
                            reference_value=ref.get(key),
                            candidate_value=cand.get(key),
                        )
                    )
                    continue
                diff = abs(float(cand[key]) - float(ref[key]))
                if not math.isfinite(diff) or diff > self.pos_eps:
                    mismatches.append(
                        _make_mismatch(
                            tick=tick,
                            action=action,
                            field=key,
                            reference_value=ref[key],
                            candidate_value=cand[key],
                            diff=diff,
                        )
                    )

            if mismatches:
                break

        return self._result(
            mismatches=mismatches,
            compared_ticks=compared_ticks,
            reference_ticks=ref_count,
            candidate_ticks=cand_count,
            reference_provenance=ref_prov,
            candidate_provenance=cand_prov,
        )

    def compare_files(
        self,
        reference_path: Path,
        candidate_path: Path,
        *,
        reference_meta: dict[str, Any] | None = None,
        candidate_meta: dict[str, Any] | None = None,
        self_determinism: bool = False,
    ) -> dict[str, Any]:
        """Load and compare two JSONL oracle trace files."""
        ref_frames, ref_file_meta = load_oracle_trace(reference_path)
        cand_frames, cand_file_meta = load_oracle_trace(candidate_path)
        merged_ref_meta = {**ref_file_meta, **(reference_meta or {})}
        merged_cand_meta = {**cand_file_meta, **(candidate_meta or {})}
        return self.compare(
            ref_frames,
            cand_frames,
            reference_meta=merged_ref_meta,
            candidate_meta=merged_cand_meta,
            self_determinism=self_determinism,
        )


def compare_oracle_traces(
    reference_frames: list[dict[str, Any]],
    candidate_frames: list[dict[str, Any]],
    *,
    exact_keys: tuple[str, ...] = DEFAULT_ORACLE_EXACT_KEYS,
    float_keys: tuple[str, ...] = DEFAULT_ORACLE_FLOAT_KEYS,
    pos_eps: float = 0.01,
    reference_meta: dict[str, Any] | None = None,
    candidate_meta: dict[str, Any] | None = None,
    self_determinism: bool = False,
) -> dict[str, Any]:
    """Compare per-tick oracle digests between reference and candidate traces."""
    oracle = DiffOracle(exact_keys=exact_keys, float_keys=float_keys, pos_eps=pos_eps)
    return oracle.compare(
        reference_frames,
        candidate_frames,
        reference_meta=reference_meta,
        candidate_meta=candidate_meta,
        self_determinism=self_determinism,
    )


def check_checkpoints(
    actual: dict[str, dict[str, str]], expected: dict[str, dict[str, Any]]
) -> list[dict[str, Any]]:
    """Verify openbof FRAME checkpoints against expected field values and tolerances."""
    failures: list[dict[str, Any]] = []
    for shot, rules in expected.items():
        if shot not in actual:
            failures.append({"shot": shot, "error": "missing checkpoint"})
            continue
        state = actual[shot]
        for key, want in rules.items():
            if key in ("x_tol", "z_tol"):
                continue
            if key not in state:
                failures.append(
                    {"shot": shot, "field": key, "expected": want, "actual": None}
                )
                continue
            if key in ("x", "z") and f"{key}_tol" in rules:
                actual_val = float(state[key])
                want_val = float(want)
                tol_val = float(rules[f"{key}_tol"])
                diff = abs(actual_val - want_val)
                if (
                    not (
                        math.isfinite(actual_val)
                        and math.isfinite(want_val)
                        and math.isfinite(tol_val)
                        and math.isfinite(diff)
                    )
                    or diff > tol_val
                ):
                    failures.append(
                        {
                            "shot": shot,
                            "field": key,
                            "expected": want,
                            "actual": state[key],
                        }
                    )
            elif str(state[key]) != str(want):
                failures.append(
                    {"shot": shot, "field": key, "expected": want, "actual": state[key]}
                )
    return failures


def compare_audio(directory: Path, rate: int) -> dict[str, Any]:
    """Compare pre-device stereo samples, including silence, length and stereo order."""
    left, right = hashlib.sha256(), hashlib.sha256()
    offset = 0
    mismatch = None
    with (
        wave.open(str(directory / "reference.wav"), "rb") as wav,
        (directory / "openbof.pcm").open("rb") as raw,
    ):
        if (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) != (rate, 2, 2):
            raise ValueError(f"expected stereo S16 at {rate} Hz")
        while True:
            a = wav.readframes(16384)
            b = raw.read(65536)
            if not a and not b:
                break
            if mismatch is None and a != b:
                i = next(
                    (i for i, (l, r) in enumerate(zip(a, b)) if l != r),
                    min(len(a), len(b)),
                )
                mismatch = (offset + i) // 4
            left.update(a)
            right.update(b)
            offset += len(a)
        if offset == 0 or offset != wav.getnframes() * 4:
            raise ValueError("empty or incomplete reference PCM")
        return {
            "rate": rate,
            "frames": offset // 4,
            "reference_sha256": left.hexdigest(),
            "openbof_sha256": right.hexdigest(),
            "first_different_frame": mismatch,
        }


def _validate_audio_args(args: argparse.Namespace) -> None:
    if (
        sys.byteorder != "little"
        or not args.openbof_script
        or not args.reference_frames
    ):
        raise ValueError(
            "audio comparison requires a little-endian host, timed script and reference frame count"
        )
    if any((args.out / name).exists() for name in ("reference.wav", "openbof.pcm")):
        raise ValueError("use a new output directory for audio comparison")


def _collect_runner_outputs(
    summary: dict[str, Any], failures: list[dict[str, Any]]
) -> dict[str, set[Path]]:
    produced: dict[str, set[Path]] = {}
    for name in ("reference", "openbof"):
        if name not in summary:
            continue
        run = summary[name]
        if run["returncode"]:
            failures.append({"runner": name, "returncode": run["returncode"]})
        for shot in run["missing_shots"]:
            failures.append(
                {"runner": name, "shot": shot, "error": "missing or stale PNG"}
            )
        produced[name] = {Path(p).resolve() for p in run["shots"]}
    return produced


def _check_openbof_frames(
    run: dict[str, Any], differential: bool, failures: list[dict[str, Any]]
) -> None:
    for err in run.get("frame_errors", []):
        failures.append({"error": "FRAME parse error", "detail": err})
    if (
        run["frame_count"] != run["command_count"]
        or len(run["timeline"]) != run["frame_count"]
        or (differential and not run["frame_count"])
    ):
        failures.append(
            {
                "error": "FRAME count mismatch",
                "expected": run["command_count"],
                "actual": run["frame_count"],
            }
        )


def _check_audio_output(
    args: argparse.Namespace, summary: dict[str, Any], failures: list[dict[str, Any]]
) -> None:
    rates = {
        int(cp["sample_rate"]) for cp in summary["openbof"]["checkpoints"].values()
    }
    if len(rates) != 1:
        raise ValueError("expected one sample rate across audio checkpoints")
    audio = summary["audio"] = compare_audio(args.out, rates.pop())
    if audio["first_different_frame"] is not None:
        failures.append(
            {"error": "source PCM differs", "frame": audio["first_different_frame"]}
        )


def _run_oracle_parity_checks(
    args: argparse.Namespace, summary: dict[str, Any], failures: list[dict[str, Any]]
) -> None:
    scenario = getattr(args, "oracle_scenario", None) or "act1_vertical_slice"
    disc_path = args.disc if str(args.disc) else None
    config = resolve_decomp_reference_config(
        driver_bin=getattr(args, "decomp_reference_bin", None),
        repo_dir=getattr(args, "decomp_reference_repo", None),
        pinned_revision=getattr(args, "decomp_revision", None),
        build_flags=getattr(args, "decomp_build_flag", None),
        hooks=getattr(args, "decomp_hook", None),
        data_path=getattr(args, "decomp_data", None) or disc_path,
        input_sequence=getattr(args, "decomp_input", None),
        scenario=scenario,
        seed=getattr(args, "oracle_seed", 0),
        frames=args.reference_frames,
        captured_trace=getattr(args, "reference_oracle_trace", None),
    )
    ref_run = run_decomp_reference(config, args.out / "decomp_reference")
    summary["decomp_reference"] = ref_run

    if ref_run["status"] == "SKIPPED":
        summary["skipped"] = True
        summary["oracle_parity"] = {
            "status": "SKIPPED",
            "ok": False,
            "skipped": True,
            "pinned_revision": ref_run["pinned_revision"],
            "scenario": ref_run["scenario"],
            "reason": ref_run["reason"],
        }
        return

    if ref_run["status"] != "OK":
        summary["oracle_parity"] = {
            "status": "FAIL",
            "ok": False,
            "skipped": False,
            "pinned_revision": ref_run["pinned_revision"],
            "scenario": ref_run["scenario"],
            "reason": ref_run["reason"],
        }
        failures.append(
            {"error": "decomp reference runner failed", "detail": ref_run["reason"]}
        )
        return

    cand_trace_path = getattr(args, "candidate_oracle_trace", None)
    if cand_trace_path is None:
        summary["oracle_parity"] = {
            "status": "FAIL",
            "ok": False,
            "skipped": False,
            "pinned_revision": ref_run["pinned_revision"],
            "scenario": ref_run["scenario"],
            "reason": "missing --candidate-oracle-trace for oracle parity comparison",
        }
        failures.append(
            {"error": "missing --candidate-oracle-trace for oracle parity comparison"}
        )
        return

    ref_frames, ref_meta = load_oracle_trace(Path(ref_run["trace_path"]))
    cand_frames, cand_meta = load_oracle_trace(cand_trace_path)
    if "provenance" not in ref_meta and ref_run.get("provenance") is not None:
        ref_meta = {**ref_meta, "provenance": ref_run["provenance"]}

    oracle = DiffOracle(pos_eps=getattr(args, "oracle_pos_eps", 0.01))
    diff = oracle.compare(
        ref_frames,
        cand_frames,
        reference_meta=ref_meta,
        candidate_meta=cand_meta,
        self_determinism=bool(getattr(args, "self_determinism", False)),
    )

    explicit_scenario = getattr(args, "oracle_scenario", None)
    if explicit_scenario in PARITY_SCENARIOS:
        ref_cov = check_scenario_coverage(ref_frames, explicit_scenario)
        cand_cov = check_scenario_coverage(cand_frames, explicit_scenario)
        diff["scenario_coverage"] = {"reference": ref_cov, "candidate": cand_cov}
        if not ref_cov["ok"] or not cand_cov["ok"]:
            diff["ok"] = False
            diff["status"] = "FAIL"
            if not ref_cov["ok"]:
                failures.append(
                    {
                        "error": "reference trace missing required scenario stages",
                        "scenario": explicit_scenario,
                        "missing_stages": ref_cov["missing_stages"],
                    }
                )
            if not cand_cov["ok"]:
                failures.append(
                    {
                        "error": "candidate trace missing required scenario stages",
                        "scenario": explicit_scenario,
                        "missing_stages": cand_cov["missing_stages"],
                    }
                )

    summary["oracle_parity"] = diff
    if diff["mismatches"]:
        failures.extend(diff["mismatches"])


def run_checks(
    args: argparse.Namespace, summary: dict[str, Any], failures: list[dict[str, Any]]
) -> None:
    if args.capture_audio:
        _validate_audio_args(args)
    if (
        args.reference_route is not None
        or args.reference_shots is not None
        or args.reference_frames is not None
    ):
        if args.reference_bin is None:
            raise ValueError(
                "--reference-bin is required when running reference route/shots/frames"
            )
        summary["reference"] = run_reference(
            args.reference_bin,
            args.disc,
            args.out / "reference",
            args.reference_route,
            args.reference_shots,
            args.reference_frames,
            args.out / "reference.wav" if args.capture_audio else None,
        )
    if args.openbof_script is not None:
        summary["openbof"] = run_openbof(
            args.openbof_bin,
            args.disc,
            args.out / "openbof",
            args.openbof_script,
            args.openbof_adapter,
            args.out / "openbof.pcm" if args.capture_audio else None,
            args.capture_only,
        )

    oracle_requested = any(
        getattr(args, attr, None) is not None
        for attr in (
            "decomp_reference_bin",
            "decomp_reference_repo",
            "reference_oracle_trace",
            "candidate_oracle_trace",
            "oracle_scenario",
        )
    )
    if oracle_requested:
        _run_oracle_parity_checks(args, summary, failures)

    produced = _collect_runner_outputs(summary, failures)
    differential = len(produced) == 2
    if "openbof" in produced:
        _check_openbof_frames(summary["openbof"], differential, failures)

    capture_requested = bool(
        args.pairs
        or produced
        or args.reference_route is not None
        or args.reference_shots is not None
        or args.reference_frames is not None
        or args.openbof_script is not None
    )
    if capture_requested or not oracle_requested:
        compare_captures(args, summary, failures, produced)
    if args.capture_audio:
        _check_audio_output(args, summary, failures)
    if args.checkpoints is not None:
        expected = json.loads(args.checkpoints.read_text(encoding="utf-8"))
        actual = summary.get("openbof", {}).get("checkpoints", {})
        cp_failures = check_checkpoints(actual, expected)
        summary["checkpoint_failures"] = cp_failures
        failures.extend(cp_failures)


def _resolve_capture_pairs(
    args: argparse.Namespace,
    summary: dict[str, Any],
    produced: dict[str, set[Path]],
    differential: bool,
) -> list[tuple[str, Path, Path]]:
    pairs: list[tuple[str, Path, Path]] = []
    if args.pairs:
        for spec in args.pairs:
            name, paths = spec.split("=", 1)
            ref_str, ob_str = paths.split(":", 1)
            pairs.append((name, Path(ref_str), Path(ob_str)))
        return pairs
    if differential:
        labels = summary["reference"]["shot_labels"]
        reference = {p.stem: p for p in produced["reference"]}
        for ob in sorted(produced["openbof"]):
            stem = labels.get(ob.stem, ob.stem)
            if stem in reference:
                pairs.append((ob.stem, reference[stem], ob))
    return pairs


def _compare_single_pair(
    name: str,
    left: Path,
    right: Path,
    args: argparse.Namespace,
    summary: dict[str, Any],
    failures: list[dict[str, Any]],
    differential: bool,
) -> None:
    try:
        result = compare_pngs(left, right, args.out / "compare" / f"{name}.png")
    except (OSError, ValueError, struct.error, zlib.error) as error:
        failures.append({"shot": name, "error": str(error)})
        return
    if differential:
        expected = summary["reference"]["ticks"].get(left.stem)
        actual = summary["openbof"]["checkpoints"].get(right.stem, {}).get("ticks")
        result.update(reference_tick=expected, openbof_tick=actual)
        if expected is None or actual != str(expected):
            failures.append(
                {"shot": name, "error": "capture tick missing or different"}
            )
    summary["comparisons"].append(result)
    if not result["identical"]:
        failures.append({"shot": name, "error": "PNG pixels or dimensions differ"})


def compare_captures(
    args: argparse.Namespace,
    summary: dict[str, Any],
    failures: list[dict[str, Any]],
    produced: dict[str, set[Path]],
) -> None:
    """Only explicit standalone pairs can supply files from outside this run."""
    differential = len(produced) == 2
    pairs = _resolve_capture_pairs(args, summary, produced, differential)
    if not pairs and (differential or not produced):
        failures.append({"error": "no PNG pairs"})
    unmatched = {key: paths.copy() for key, paths in produced.items()}
    for name, left, right in pairs:
        if not name or Path(name).name != name:
            raise ValueError(f"invalid pair name: {name}")
        files = {"reference": left.resolve(), "openbof": right.resolve()}
        if any(files[key] not in paths for key, paths in produced.items()):
            failures.append({"shot": name, "error": "PNG not produced by this run"})
            continue
        for key, paths in unmatched.items():
            paths.discard(files[key])
        _compare_single_pair(name, left, right, args, summary, failures, differential)
    if differential:
        for runner, paths in unmatched.items():
            for path in sorted(paths):
                failures.append(
                    {"runner": runner, "shot": str(path), "error": "unmatched PNG"}
                )
