"""Command-line interface for the differential parity harness."""

import argparse
import json
import os
import wave
from pathlib import Path
from typing import Any

from .checks import run_checks
from .runners import PARITY_SCENARIOS, PINNED_DECOMP_REVISION


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Differential black-box harness for openbof against an external reference executable."
    )
    parser.add_argument(
        "--disc", type=Path, default=Path(os.environ.get("BOF3_DISC", ""))
    )
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument(
        "--openbof-bin", type=Path, default=Path("build/linux-dev/bin/openbof")
    )
    parser.add_argument(
        "--reference-bin",
        type=Path,
        default=None,
        help="Optional external reference executable for black-box differential verification.",
    )
    parser.add_argument("--openbof-script", type=Path)
    parser.add_argument("--openbof-adapter", type=Path)
    parser.add_argument("--reference-route", type=Path)
    parser.add_argument("--reference-shots", type=str)
    parser.add_argument("--reference-frames", type=int)
    parser.add_argument(
        "--pairs", action="append", default=[], help="name=reference_png:openbof_png"
    )
    parser.add_argument("--checkpoints", type=Path)
    parser.add_argument(
        "--capture-audio",
        action="store_true",
        help="Record source PCM for a fresh replay directory.",
    )
    parser.add_argument("--capture-only", action="store_true")
    parser.add_argument(
        "--decomp-reference-bin",
        type=Path,
        default=None,
        help=(
            "Isolated native bof3-decomp reference driver executable "
            "(fallback env: BOF3_DECOMP_REF_BIN)."
        ),
    )
    parser.add_argument(
        "--decomp-reference-repo",
        type=Path,
        default=None,
        help=(
            "Optional isolated bof3-decomp checkout verified against the pinned revision "
            "(fallback env: BOF3_DECOMP_REF_REPO)."
        ),
    )
    parser.add_argument(
        "--decomp-revision",
        type=str,
        default=None,
        help=f"Pinned bof3-decomp revision (default: {PINNED_DECOMP_REVISION}).",
    )
    parser.add_argument(
        "--decomp-build-flag",
        action="append",
        default=None,
        help="Repeatable build flag recorded and forwarded to the isolated reference driver.",
    )
    parser.add_argument(
        "--decomp-hook",
        action="append",
        default=None,
        help="Repeatable instrumentation hook forwarded to the isolated reference driver.",
    )
    parser.add_argument(
        "--decomp-data",
        type=Path,
        default=None,
        help="Game data or disc image path for the isolated reference driver (fallback env: BOF3_DECOMP_DATA).",
    )
    parser.add_argument(
        "--decomp-input",
        type=Path,
        default=None,
        help="Deterministic input sequence file for the isolated reference driver (fallback env: BOF3_DECOMP_INPUT).",
    )
    parser.add_argument(
        "--reference-oracle-trace",
        type=Path,
        default=None,
        help="Independently captured reference JSONL oracle trace (fallback env: BOF3_DECOMP_TRACE).",
    )
    parser.add_argument(
        "--candidate-oracle-trace",
        type=Path,
        default=None,
        help="Candidate JSONL oracle trace to compare against the reference trace.",
    )
    parser.add_argument(
        "--oracle-scenario",
        type=str,
        default=None,
        choices=sorted(PARITY_SCENARIOS),
        help="Named repeatable parity scenario whose stage coverage must be satisfied.",
    )
    parser.add_argument("--oracle-seed", type=int, default=0)
    parser.add_argument("--oracle-pos-eps", type=float, default=0.01)
    parser.add_argument(
        "--self-determinism",
        action="store_true",
        help="Explicitly allow identical provenance for a self-determinism check.",
    )
    parser.add_argument(
        "--allow-skipped",
        action="store_true",
        help="Allow exit code 0 under --strict when reference coverage is explicitly SKIPPED.",
    )
    parser.add_argument("--strict", action="store_true")
    return parser.parse_args(argv)


def main(argv: list[str]) -> int:
    args = parse_args(argv)
    args.out.mkdir(parents=True, exist_ok=True)
    failures: list[dict[str, Any]] = []
    summary: dict[str, Any] = {
        "disc": str(args.disc),
        "comparisons": [],
        "failures": failures,
    }
    try:
        run_checks(args, summary, failures)
    except (OSError, TypeError, ValueError, KeyError, wave.Error, EOFError) as error:
        failures.append({"error": str(error)})
    skipped = bool(summary.get("skipped"))
    if skipped and not failures:
        summary["ok"] = False
        summary["status"] = "SKIPPED"
    else:
        summary["ok"] = not failures
        summary["status"] = "PASS" if not failures else "FAIL"
    summary_path = args.out / "summary.json"
    summary_path.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(
        f"Wrote {summary_path} (status={summary['status']}, ok={summary['ok']}, "
        f"pairs={len(summary['comparisons'])}, failures={len(failures)})"
    )
    if args.strict and (failures or (skipped and not args.allow_skipped)):
        return 1
    return 0
