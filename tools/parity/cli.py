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
        description="Differential parity harness for openbof vs bof3-enhanced."
    )
    parser.add_argument(
        "--disc", type=Path, default=Path(os.environ.get("BOF3_DISC", ""))
    )
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument(
        "--openbof-bin", type=Path, default=Path("build/linux-sdl-gpu/bin/openbof")
    )
    repo_parent = Path(__file__).resolve().parents[3]
    default_classic = repo_parent / "classic/build/linux-x64/bin/bof3-classic"
    parser.add_argument(
        "--enhanced-bin",
        type=Path,
        default=repo_parent / "enhanced/build/linux-x64/bin/bof3-enhanced",
    )
    parser.add_argument(
        "--classic-bin",
        type=Path,
        default=default_classic if default_classic.exists() else None,
        help="Optional read-only Classic reference binary.",
    )
    parser.add_argument("--openbof-script", type=Path)
    parser.add_argument("--openbof-adapter", type=Path)
    parser.add_argument("--enhanced-route", type=Path)
    parser.add_argument("--enhanced-shots", type=str)
    parser.add_argument("--enhanced-frames", type=int)
    parser.add_argument(
        "--pairs", action="append", default=[], help="name=enhanced_png:openbof_png"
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
