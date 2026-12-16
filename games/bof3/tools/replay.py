"""Replay a pinned USA controller stream twice with independent profiles and exact comparisons."""

import argparse
import csv
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import tomllib

ROOT = Path(__file__).resolve().parents[3]
VANILLA = (
    "# bof3-replay-v1 vanilla=true fast_cd=false text=1 rollback=false desert=false "
    "no_encounters=false exp=1 zenny=1 drops=1 rng=original skip_logo=false"
)
BUTTONS = {
    "up": "up",
    "down": "down",
    "left": "left",
    "right": "right",
    "start": "menu",
    "select": "rewind",
    "cross": "confirm",
    "circle": "cancel",
    "square": "aux_west",
    "triangle": "aux_north",
    "l1": "previous",
    "r1": "next",
    "l2": "action",
    "r2": "leader",
}


def digest(path: Path) -> str:
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def read_disc(cue: Path, expected: list[str]) -> list[str]:
    tracks = re.findall(r'^FILE "(.+?)" BINARY$', cue.read_text(), re.MULTILINE)
    actual = [digest(cue.parent / track) for track in tracks]
    if actual != expected:
        raise ValueError("USA CUE track hashes differ from the replay")
    return actual


def recording(path: Path) -> tuple[dict, list[str]]:
    """Compile the native Enhanced replay into bounded OpenBOF controller spans.

    Each hold starts after the named number of ticks. Observations sample the
    completed tick before the next button change, including during idle gaps.
    """
    header, *lines = path.read_text().splitlines()
    if header != VANILLA:
        raise ValueError("this provider requires the exact vanilla recording rules")
    metadata = []
    markers = {}
    shots = {}
    changes = {0: "none"}
    end = 0
    for line in lines:
        if not line:
            continue
        if line.startswith("# shot "):
            _, _, tick, label, area = line.split()
            at = int(tick)
            if not re.fullmatch("[a-z0-9_]+", label) or label in markers or at in shots:
                raise ValueError(f"invalid or duplicate shot {line}")
            markers[label] = [at, area]
            shots[at] = label
        elif line.startswith("# "):
            metadata.append(line[2:])
        else:
            hold = re.fullmatch(
                r"at ([0-9]+) hold ([a-z0-9 ]+) for ([1-9][0-9]*)", line
            )
            if not hold or int(hold[1]) < end:
                raise ValueError(f"invalid or overlapping hold {line}")
            start = int(hold[1])
            keys = hold[2].split()
            if not keys or len(set(keys)) != len(keys) or set(keys) - BUTTONS.keys():
                raise ValueError(f"unsupported button chord {line}")
            changes[start] = "+".join(BUTTONS[k] for k in keys)
            end = start + int(hold[3])
            changes[end] = "none"
    case = tomllib.loads("\n".join(metadata))
    policy = {
        "version": 1,
        "serial": "SLUS-00422",
        "tick_rate": [53693175, 897619],
        "soak_seed": 0,
        "dimensions": [1280, 960],
        "audio_rate": 44100,
    }
    if any(case.get(k) != v for k, v in policy.items()):
        raise ValueError(
            "unsupported replay version, disc, clock, seed or output format"
        )
    allowed = {
        "track_sha256",
        "ticks",
        "pcm_sha256",
        "start",
        "images",
        "cards",
        "final_cards",
        "provenance",
    }
    if unexpected := case.keys() - policy.keys() - allowed:
        raise ValueError(f"unsupported replay parameters {sorted(unexpected)}")
    if case["start"] not in ("blank", "camp", "cards") or len(
        case.get("cards", [])
    ) != (0 if case["start"] == "blank" else 2):
        raise ValueError("inconsistent initial card state")
    for key in ("track_sha256", "cards", "final_cards"):
        if key in case and (
            len(case[key]) != 2
            or not all(re.fullmatch("[a-f0-9]{64}", value) for value in case[key])
        ):
            raise ValueError(f"invalid {key} digest list")
    if not re.fullmatch("[a-f0-9]{64}", case["pcm_sha256"]):
        raise ValueError("invalid PCM digest")
    ticks = case["ticks"]
    if type(ticks) is not int or ticks <= 0:
        raise ValueError("invalid recording duration")
    if not shots or end > ticks or min(shots) <= 0 or max(shots) > ticks:
        raise ValueError("missing observations or events outside recording")
    images = [at for at, _ in case["images"]]
    if not images or images != sorted(images) or images[0] < 1 or images[-1] > ticks:
        raise ValueError("invalid image timeline")
    previous = 0
    buttons = "none"
    commands = []
    for at in sorted({ticks, *shots, *images, *changes} - {0}):
        while previous < at:
            length = min(36000, at - previous)
            if previous in changes:
                buttons = changes[previous]
            previous += length
            marker = " " + shots[previous] if previous in shots else ""
            commands.append(f"{buttons} {length}{marker}")
    return dict(case, markers=markers, rules=header), commands


def play(
    args: argparse.Namespace, case: dict, out: Path, route: Path, inputs: Path
) -> dict:
    enhanced = out / "enhanced"
    profile = out / "openbof/profile"
    for start in [enhanced, profile]:
        folder = start / "saves"
        folder.mkdir(parents=True)
        for port, expected in enumerate(case.get("cards", []), 1):
            card = folder / f"card{port}.mcr"
            shutil.copyfile(args.cards / card.name, card)
            if digest(card) != expected:
                raise ValueError(f"card {port} differs from fixture")
    env = {
        key: value for key, value in os.environ.items() if not key.startswith("BOF3_")
    }
    env["BOF3_SAVE_DIR"] = str(enhanced / "saves")
    env["SDL_GPU_DRIVER"] = "vulkan"
    for name in (
        "HOME",
        "XDG_CONFIG_HOME",
        "XDG_CACHE_HOME",
        "XDG_DATA_HOME",
        "XDG_STATE_HOME",
    ):
        env[name] = str(out / name)
    checkpoints = out / "expected.json"
    checkpoints.write_text(
        json.dumps(
            {
                label: {
                    "mode": "Session",
                    "ticks": tick,
                    "area": image,
                    "stubs": 0,
                    "sample_rate": case["audio_rate"],
                }
                for label, (tick, image) in case["markers"].items()
            }
        )
    )
    cmd = [
        sys.executable,
        "-B",
        ROOT / "tools/verify_parity.py",
        "--strict",
        "--capture-audio",
        "--out",
        out,
        "--disc",
        args.disc,
        "--enhanced-bin",
        args.enhanced_bin,
        "--enhanced-route",
        route,
        "--enhanced-frames",
        str(case["ticks"]),
        "--openbof-bin",
        args.build / "bin/openbof",
        "--openbof-adapter",
        args.build / "lib/game_session.so",
        "--openbof-script",
        inputs,
        "--checkpoints",
        checkpoints,
    ]
    if args.capture_only:
        cmd.append("--capture-only")
    result = subprocess.run(cmd, env=env, cwd=ROOT, check=False)
    report = json.loads((out / "summary.json").read_text())
    reference = json.loads((enhanced / "report.json").read_text())
    failures = report["failures"]
    if result.returncode and not failures:
        failures.append({"error": "runner failed"})
    if (
        reference["seed"] != case["soak_seed"]
        or reference["vblanks"] != case["ticks"]
        or reference["stubs"]
        or reference["low_reads"]
        or reference["status"]
    ):
        failures.append({"error": "reference timeline or status changed"})
    if any(
        pair["openbof_size"] != case["dimensions"] for pair in report["comparisons"]
    ):
        failures.append({"error": "wrong capture dimensions"})
    audio = report.get("audio", {})
    if audio.get("openbof_sha256") != case["pcm_sha256"]:
        failures.append({"error": "source PCM baseline changed"})
    images = [[event["vblank"], event["image"]] for event in reference["images"]]
    if images != case["images"]:
        failures.append({"error": "reference image timeline differs"})
    observed = report["openbof"]["timeline"]
    installed = {tick: area for tick, area, _ in observed}
    for tick, area in dict(case["images"]).items():
        if installed.get(tick) != area:
            failures.append(
                {
                    "error": "unexpected installed image",
                    "tick": tick,
                    "expected": area,
                    "actual": installed.get(tick),
                }
            )
    if (
        not observed
        or observed[-1][0] != case["ticks"]
        or any(stubs for _, _, stubs in observed)
    ):
        failures.append({"error": "client timeline incomplete or invoked a stub"})
    outputs = {
        str(p.relative_to(out)): digest(p)
        for base in [enhanced, out / "openbof"]
        for p in base.glob("*.png")
    }
    for port in (1, 2):
        name = f"card{port}.mcr"
        for owner, folder in (("openbof", profile), ("enhanced", enhanced)):
            outputs[f"{owner}/{name}"] = digest(folder / "saves" / name)
        expected = case.get("final_cards", case.get("cards"))
        if outputs[f"openbof/{name}"] != outputs[f"enhanced/{name}"] or (
            expected and outputs[f"openbof/{name}"] != expected[port - 1]
        ):
            failures.append({"error": "unexpected card contents", "card": name})
    return {
        "timeline": observed,
        "audio": audio,
        "outputs": outputs,
        "checkpoints": report["openbof"]["checkpoints"],
        "reference_images": reference["images"],
        "flat_route": digest(enhanced / "route_raw.txt"),
        "failures": failures,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("replay", type=Path, help="Enhanced-compatible .replay file")
    parser.add_argument("--disc", type=Path, default=os.getenv("BOF3_DISC"))
    parser.add_argument("--cards", type=Path)
    parser.add_argument("--build", type=Path, default=ROOT / "build/linux-sdl-gpu")
    parser.add_argument(
        "--enhanced-bin",
        type=Path,
        default=ROOT.parent / "enhanced/build/linux-x64/bof3-enhanced",
    )
    parser.add_argument("--out", type=Path, default=ROOT / "build/port/replays")
    parser.add_argument("--trials", type=int, default=2)
    parser.add_argument(
        "--capture-only", action="store_true", help="Present only at shot markers"
    )
    args = parser.parse_args()
    route = args.replay.resolve()
    if args.replay.parent == Path(".") and not args.replay.suffix:
        route = ROOT / "games/bof3/tests/replays" / (args.replay.name + ".replay")
    case, commands = recording(route)
    if not args.disc or args.trials < 1 or bool(case.get("cards")) != bool(args.cards):
        parser.error(
            "provide the USA CUE, positive trial count, and --cards only for a saved start"
        )
    args.disc = args.disc.resolve()
    args.enhanced_bin = args.enhanced_bin.resolve()
    args.build = args.build.resolve()
    tracks = read_disc(args.disc, case["track_sha256"])
    lib = args.build / "lib"
    cache = (args.build / "CMakeCache.txt").read_text()
    match = re.search(r"^BOF3_SESSION_LIBRARY:FILEPATH=(.+)$", cache, re.MULTILINE)
    if not match:
        parser.error("configure BOF3_SESSION_LIBRARY before replaying")
    provider = Path(match[1])
    with (provider.parent / "retirement.tsv").open() as manifest:
        pins = next(csv.DictReader(manifest, delimiter="\t"), None)
        if not pins:
            parser.error("missing runtime pin inventory")
    args.out.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix=route.stem + "-", dir=args.out.resolve()))
    inputs = root / "commands.txt"
    inputs.write_text("\n".join(commands) + "\n")
    files = [
        args.build / "bin/openbof",
        lib / "libbof3_game.so",
        lib / "game_session.so",
        *sorted(lib.glob("libengine*.so")),
        provider,
        args.enhanced_bin,
        inputs,
        route,
        args.disc,
    ]
    evidence = {
        "case": route.stem,
        "parameters": case,
        "capture_only": args.capture_only,
        "environment": {
            "video": "offscreen",
            "audio": "dummy",
            "gpu": "vulkan",
            "packs": [],
        },
        "provider": {k: pins[k] for k in ("decomp", "enhanced")},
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
    print(f"{root} repeatable={evidence['repeatable']} exact={exact}")
    return int(not repeatable or not exact)


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise SystemExit(f"replay failed: {error}") from error
