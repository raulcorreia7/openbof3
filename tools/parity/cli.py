"""Command-line interface for the differential parity harness."""

import argparse
import json
import os
import wave
from pathlib import Path
from typing import Any

from .checks import run_checks


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Differential black-box harness for openbof against an external reference executable."
    )
    parser.add_argument(
        "--disc", type=Path, default=Path(os.environ.get("BOF3_DISC", ""))
    )
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument(
        "--openbof-bin", type=Path, default=Path("build/linux-debug/bin/openbof")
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
    except (OSError, ValueError, KeyError, wave.Error, EOFError) as error:
        failures.append({"error": str(error)})
    summary["ok"] = not failures
    summary_path = args.out / "summary.json"
    summary_path.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(
        f"Wrote {summary_path} (ok={summary['ok']}, pairs={len(summary['comparisons'])}, failures={len(failures)})"
    )
    if args.strict and failures:
        return 1
    return 0
