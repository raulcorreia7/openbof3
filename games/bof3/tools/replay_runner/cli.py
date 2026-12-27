"""Command-line interface for the replay harness."""

import argparse
import json
import os
import subprocess
import tempfile
from pathlib import Path

from disc_source import cue_tracks, resolve_disc

from .audit import audit
from .model import ENVIRONMENT, REPLAYS, ROOT
from .recording import digest, recording
from .trial import play, preflight


def _build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "replay", type=Path, nargs="?", help="Reference-compatible .replay file"
    )
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument(
        "--preflight",
        action="store_true",
        help="Validate one recording or all bundled recordings without playing",
    )
    modes.add_argument(
        "--audit",
        type=Path,
        nargs="+",
        metavar="EVIDENCE",
        help="Recheck saved evidence.json files without playing",
    )
    parser.add_argument("--disc", type=Path, default=os.getenv("BOF3_DISC"))
    parser.add_argument("--cards", type=Path)
    parser.add_argument("--build", type=Path, default=ROOT / "build/linux-release")
    parser.add_argument(
        "--reference-bin",
        type=Path,
        default=None,
        help="External reference executable for differential replay verification.",
    )
    parser.add_argument("--out", type=Path, default=ROOT / "build/replays")
    parser.add_argument("--trials", type=int, default=2)
    parser.add_argument(
        "--capture-only", action="store_true", help="Present only at shot markers"
    )
    parser.add_argument(
        "--through",
        metavar="SHOT",
        help="Stop at the named shot marker; partial runs have no full PCM or card baseline",
    )
    return parser


def _prepare_replay_run(
    parser: argparse.ArgumentParser, args: argparse.Namespace, case: dict
) -> tuple[list[str], Path]:
    if (
        not args.disc
        or args.reference_bin is None
        or args.trials < 1
        or bool(case.get("cards")) != bool(args.cards)
    ):
        parser.error(
            "provide the USA CUE, --reference-bin, positive trial count, and --cards only for a saved start"
        )
    args.disc = Path(resolve_disc(str(args.disc)))
    args.reference_bin = args.reference_bin.resolve()
    args.build = args.build.resolve()
    try:
        args.disc, bins = cue_tracks(args.disc)
        tracks = [digest(track) for track in bins]
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
    if tracks != case["track_sha256"]:
        parser.error("USA CUE track hashes differ from the replay")
    lib = args.build / "lib"
    for required in (
        args.build / "bin/openbof",
        lib / "game.so",
        lib / "bof3_importer.so",
    ):
        if not required.is_file():
            parser.error("run make game before replaying")
    return tracks, lib


def _execute_trials(
    args: argparse.Namespace,
    route: Path,
    case: dict,
    commands: list[str],
    tracks: list[str],
    lib: Path,
) -> int:
    args.out.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix=route.stem + "-", dir=args.out.resolve()))
    inputs = root / "commands.txt"
    inputs.write_text("\n".join(commands) + "\n")
    files = [
        args.build / "bin/openbof",
        lib / "game.so",
        lib / "bof3_importer.so",
        *sorted(lib.glob("libengine*.so")),
        args.reference_bin,
        inputs,
        route,
        args.disc,
    ]
    evidence = {
        "case": route.stem,
        "parameters": case,
        "through": args.through,
        "capture_only": args.capture_only,
        "traced": False,
        "environment": ENVIRONMENT,
        "openbof": subprocess.check_output(
            ["git", "describe", "--always", "--dirty", "--abbrev=40"],
            cwd=ROOT,
            text=True,
        ).strip(),
        "track_sha256": tracks,
        "files": {f.name: digest(f) for f in files},
        "trials": [],
    }
    for trial in range(args.trials):
        observed = play(args, case, root / str(trial), route, inputs)
        evidence["trials"].append(observed)
        (root / "evidence.json").write_text(json.dumps(evidence, indent=2) + "\n")
    repeatable = all(item == evidence["trials"][0] for item in evidence["trials"])
    exact = all(not item["failures"] for item in evidence["trials"])
    evidence.update(repeatable=repeatable if args.trials > 1 else None, exact=exact)
    (root / "evidence.json").write_text(json.dumps(evidence, indent=2) + "\n")
    partial = f" partial-through={args.through}" if args.through else ""
    print(f"{root} repeatable={evidence['repeatable']} exact={exact}{partial}")
    return int(not repeatable or not exact)


def main() -> int:
    parser = _build_parser()
    args = parser.parse_args()
    if args.replay and args.replay.parent == Path(".") and not args.replay.suffix:
        args.replay = REPLAYS / (args.replay.name + ".replay")
    if args.audit:
        if args.through:
            parser.error(
                "--through is recorded in evidence and is not used with --audit"
            )
        return audit(args.audit, args.replay)
    if not args.replay:
        if args.through:
            parser.error("--through requires a recording")
        if not args.preflight:
            parser.error("choose a recording, --preflight or --audit")
        return preflight(sorted(REPLAYS.glob("*.replay")))
    route = args.replay.resolve()
    if args.preflight:
        return preflight([route], args.through)
    case, commands = recording(route, args.through)
    tracks, lib = _prepare_replay_run(parser, args, case)
    return _execute_trials(args, route, case, commands, tracks, lib)
