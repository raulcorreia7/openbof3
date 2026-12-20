"""Replay a pinned USA controller stream twice with independent profiles and exact comparisons."""

import argparse
import csv
import hashlib
import itertools
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import wave
import zlib
from pathlib import Path

import image_trace
import tomllib
from disc_source import cue_tracks, resolve_disc

ROOT = Path(__file__).resolve().parents[3]
REPLAYS = ROOT / "games/bof3/tests/replays"
ENVIRONMENT = {"video": "offscreen", "audio": "dummy", "gpu": "vulkan", "packs": []}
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
    "select": "select",
    "cross": "confirm",
    "circle": "cancel",
    "square": "aux_west",
    "triangle": "aux_north",
    "l1": "previous",
    "r1": "next",
    "l2": "action",
    "r2": "leader",
    "l3": "l3",
    "r3": "r3",
}


def digest(path: Path) -> str:
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def resident_top_at(tops: list, tick: int) -> str | None:
    top = None
    for at, image in tops:
        if at > tick:
            break
        top = image
    return top


def recording(path: Path, through: str | None = None) -> tuple[dict, list[str]]:
    """Compile the native Enhanced replay into bounded OpenBOF controller spans.

    Each hold starts after the named number of ticks. Observations sample the
    completed tick before the next button change, including during idle gaps.
    A partial run stops at the named shot marker and drops later expectations.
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
    if any(type(case.get(k)) is not type(v) or case[k] != v for k, v in policy.items()):
        raise ValueError(
            "unsupported replay version, disc, clock, seed or output format"
        )
    allowed = {
        "track_sha256",
        "ticks",
        "pcm_sha256",
        "start",
        "images",
        "residency",
        "cards",
        "final_cards",
        "provenance",
    }
    if unexpected := case.keys() - policy.keys() - allowed:
        raise ValueError(f"unsupported replay parameters {sorted(unexpected)}")
    if ("images" in case) == ("residency" in case):
        raise ValueError("provide exactly one of images or residency")
    if case["start"] not in ("blank", "camp", "cards") or len(
        case.get("cards", [])
    ) != (0 if case["start"] == "blank" else 2):
        raise ValueError("inconsistent initial card state")
    if "track_sha256" not in case:
        raise ValueError("missing track hashes")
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
    if "residency" in case:
        resident_tops, case["images"] = image_trace.timeline(case["residency"], ticks)
        case["resident_tops"] = resident_tops
        for label, (tick, area) in markers.items():
            if resident_top_at(resident_tops, tick) != area:
                raise ValueError(f"shot {label} names stale resident image {area!r}")
        timeline_ticks = [tick for tick, _ in resident_tops]
    else:
        image_ticks = [at for at, _ in case["images"]]
        if (
            not image_ticks
            or any(a >= b for a, b in itertools.pairwise(image_ticks))
            or image_ticks[0] != 1
            or any(
                type(t) is not int or not isinstance(area, str) or not area
                for t, area in case["images"]
            )
            or image_ticks[-1] > ticks
        ):
            raise ValueError("invalid image timeline")
        for label, (tick, area) in markers.items():
            if not any(t <= tick and image == area for t, image in case["images"]):
                raise ValueError(f"shot {label} names an image that has not loaded yet")
        timeline_ticks = image_ticks
    if through is not None:
        if not isinstance(through, str) or through not in markers:
            raise ValueError(f"unknown through marker {through!r}")
        cutoff = markers[through][0]
        markers = {
            label: marker for label, marker in markers.items() if marker[0] <= cutoff
        }
        shots = {at: label for at, label in shots.items() if at <= cutoff}
        changes = {at: chord for at, chord in changes.items() if at <= cutoff}
        for key in ("residency", "resident_tops", "images"):
            if key in case:
                case[key] = [event for event in case[key] if event[0] <= cutoff]
        timeline_ticks = [at for at in timeline_ticks if at <= cutoff]
        case["ticks"] = cutoff
        case["through"] = through
        case["pcm_sha256"] = None
        case["final_cards"] = None
        ticks = cutoff
    previous = 0
    buttons = "none"
    commands = []
    for at in sorted({ticks, *shots, *timeline_ticks, *changes} - {0}):
        while previous < at:
            length = min(36000, at - previous)
            if previous in changes:
                buttons = changes[previous]
            previous += length
            marker = " " + shots[previous] if previous in shots else ""
            commands.append(f"{buttons} {length}{marker}")
    return dict(case, markers=markers, rules=header), commands


def check_client_timeline(observed: list, case: dict) -> list[dict]:
    """Validate ordered samples, stub counts and resident images at command boundaries."""
    failures: list[dict] = []
    if (
        not observed
        or observed[0][0] < 1
        or observed[-1][0] != case["ticks"]
        or any(a[0] >= b[0] for a, b in itertools.pairwise(observed))
        or any(stubs for _, _, stubs in observed)
    ):
        failures.append(
            {"error": "client timeline incomplete, non-increasing, or invoked a stub"}
        )
    if "residency" in case:
        changes = dict(case["resident_tops"])
        expected = None
        for tick, area, _ in observed:
            expected = changes.pop(tick, expected)
            if area != expected:
                failures.append(
                    {
                        "error": "unexpected resident top",
                        "tick": tick,
                        "expected": expected,
                        "actual": area,
                    }
                )
                break
        if changes:
            failures.append(
                {"error": "missing residency event tick", "tick": min(changes)}
            )
        return failures
    # Enhanced records activations. OpenBOF reports the last *resident* image.
    # An unload can expose an earlier image without another activation.
    transitions = dict(case["images"])
    resident = []
    for tick, area, _ in observed:
        if tick in transitions:
            image = transitions.pop(tick)
            if image in resident:
                resident.remove(image)
            resident.append(image)
        elif area in resident:
            del resident[resident.index(area) + 1 :]
        if not resident or area != resident[-1]:
            failures.append(
                {"error": "unexpected installed image", "tick": tick, "actual": area}
            )
            break
    if transitions:
        failures.append({"error": "missing image transition", "tick": min(transitions)})
    return failures


def expected_checkpoints(case: dict) -> dict:
    return {
        label: {
            "mode": "Session",
            "ticks": tick,
            "area": area,
            "stubs": 0,
            "sample_rate": case["audio_rate"],
        }
        for label, (tick, area) in case["markers"].items()
    }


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
    if args.trace_build:
        env["BOF3_OVERLAY_TRACE"] = str(out)
        paths = [str(args.trace_build / "openbof"), str(args.build / "lib")]
        if env.get("LD_LIBRARY_PATH"):
            paths.append(env["LD_LIBRARY_PATH"])
        env["LD_LIBRARY_PATH"] = os.pathsep.join(paths)
    for name in (
        "HOME",
        "XDG_CONFIG_HOME",
        "XDG_CACHE_HOME",
        "XDG_DATA_HOME",
        "XDG_STATE_HOME",
    ):
        env[name] = str(out / name)
    checkpoints = out / "expected.json"
    checkpoints.write_text(json.dumps(expected_checkpoints(case)))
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
        "--openbof-script",
        inputs,
        "--checkpoints",
        checkpoints,
    ]
    if case.get("through") is not None:
        cmd.extend(
            [
                "--enhanced-shots",
                ",".join(str(tick) for tick, _ in case["markers"].values()),
            ]
        )
    if args.capture_only:
        cmd.append("--capture-only")
    result = subprocess.run(cmd, env=env, cwd=ROOT, check=False)
    return trial_result(out, case, result.returncode, traced=bool(args.trace_build))


def trial_result(
    out: Path, case: dict, returncode: int = 0, *, traced: bool = False
) -> dict:
    """Check original artifacts both after capture and during offline review."""
    enhanced = out / "enhanced"
    profile = out / "openbof/profile"
    report = json.loads((out / "summary.json").read_text())
    reference = json.loads((enhanced / "report.json").read_text())
    failures = report["failures"]
    if returncode and not failures:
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
    expected_pcm = case.get("pcm_sha256")
    if expected_pcm is not None and audio.get("openbof_sha256") != expected_pcm:
        failures.append({"error": "source PCM baseline changed"})
    if (
        audio.get("rate") != case["audio_rate"]
        or not audio.get("frames")
        or audio.get("enhanced_sha256") != audio.get("openbof_sha256")
        or audio.get("first_different_frame") is not None
    ):
        failures.append({"error": "source PCM differs"})
    images = [[event["vblank"], event["image"]] for event in reference["images"]]
    if images != case["images"]:
        failures.append({"error": "reference image timeline differs"})
    observed = report["openbof"]["timeline"]
    failures.extend(check_client_timeline(observed, case))
    outputs = {
        str(p.relative_to(out)): digest(p)
        for base in [enhanced, out / "openbof"]
        for p in base.glob("*.png")
    }
    if traced:
        try:
            reference_trace, client_trace = out / "enhanced.tsv", out / "openbof.tsv"
            if reference_trace.is_symlink() or client_trace.is_symlink():
                raise ValueError("overlay traces must be local")
            if image_trace.compare(reference_trace, client_trace) != case.get(
                "residency"
            ):
                raise ValueError("ordered residency events differ from the recording")
            outputs["enhanced.tsv"] = outputs["openbof.tsv"] = digest(reference_trace)
        except (ValueError, OSError) as exc:
            failures.append({"error": f"image trace comparison failed: {exc}"})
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


def preflight(routes: list[Path], through: str | None = None) -> int:
    if not routes:
        raise ValueError("no recordings found")
    for route in routes:
        case, commands = recording(route, through)
        scope = f" partial through {through}" if through else ""
        print(
            f"{route.name}{scope} {case['ticks']} ticks, {len(commands)} commands, {len(case['markers'])} captures"
        )
    return 0


def audit_trial(out: Path, case: dict, commands: list[str], trial: dict) -> None:
    """Rebuild the result from a saved trial. Never follow paths named in its JSON."""
    from verify_parity import check_checkpoints, compare_audio

    if out.is_symlink() or any(
        p.is_symlink()
        for p in (out / "enhanced", out / "openbof", out / "openbof/profile")
    ):
        raise ValueError("trial directories must be local")
    summary = json.loads((out / "summary.json").read_text())
    reference = json.loads((out / "enhanced/report.json").read_text())
    client = json.loads((out / "openbof/report.json").read_text())
    if (
        summary["ok"] is not True
        or summary["failures"]
        or summary["enhanced"]["returncode"]
        or summary["openbof"] != client
        or client["returncode"]
        or client.get("frame_errors")
        or trial["failures"]
        or trial_result(out, case, traced="enhanced.tsv" in trial["outputs"]) != trial
    ):
        raise ValueError("failed trial or changed artifacts")
    ticks = list(itertools.accumulate(int(line.split()[1]) for line in commands))
    if (
        client["frame_count"] != len(ticks)
        or client["command_count"] != len(ticks)
        or [t for t, _, _ in client["timeline"]] != ticks
        or client["checkpoints"].keys() != case["markers"].keys()
        or check_checkpoints(client["checkpoints"], expected_checkpoints(case))
    ):
        raise ValueError("command or checkpoint mismatch")
    audio = compare_audio(out, case["audio_rate"])
    if audio != trial["audio"] or audio["first_different_frame"] is not None:
        raise ValueError("PCM changed")
    audit_captures(
        out,
        case,
        trial["outputs"],
        reference["artifacts"]["shots"],
        summary["comparisons"],
    )


def audit_captures(
    out: Path, case: dict, outputs: dict, artifacts: list, comparisons: list
) -> None:
    """Bind the original captures to the exact recording tick before comparing pixels."""
    from verify_parity import decode_png_rgba

    shots = sorted((tick, f"shot-{tick}.png") for tick, _ in case["markers"].values())
    if sorted((s["vblank"], Path(s["path"]).name) for s in artifacts) != shots:
        raise ValueError("reference captures do not match shot ticks")
    pairs = sorted(
        (
            Path(p["openbof"]).stem,
            Path(p["enhanced"]).name,
            p["enhanced_tick"],
            int(p["openbof_tick"]),
        )
        for p in comparisons
        if p["identical"] is True
    )
    expected = sorted(
        (name, f"shot-{tick}.png", tick, tick)
        for name, (tick, _) in case["markers"].items()
    )
    originals = {f"openbof/{name}.png" for name in case["markers"]} | {
        f"enhanced/{path}" for _, path in shots
    }
    if {key for key in outputs if key.endswith(".png")} != originals or any(
        (out / path).is_symlink() for path in originals
    ):
        raise ValueError("unexpected PNG in trial")
    if pairs != expected or len(pairs) != len(comparisons):
        raise ValueError("mismatched or missing comparisons")
    for name, reference_name, _, _ in expected:
        first = decode_png_rgba(out / "enhanced" / reference_name)
        second = decode_png_rgba(out / "openbof" / f"{name}.png")
        if first != second or list(first[:2]) != case["dimensions"]:
            raise ValueError(f"{name} capture differs")


def audit_file(path: Path, route: Path | None = None) -> None:
    evidence = json.loads(path.read_text())
    root = path.parent
    name = evidence["case"]
    if not re.fullmatch(r"[a-z0-9_-]+", name):
        raise ValueError("invalid case name")
    if route is None:
        route = REPLAYS / f"{name}.replay"
    elif route.stem != name:
        raise ValueError(f"{name} does not match {route.name}")
    parameters = evidence["parameters"]
    if not isinstance(parameters, dict):
        raise TypeError("invalid recording parameters")
    through = parameters.get("through")
    if evidence.get("through") != through:
        raise ValueError("recording scope changed")
    case, commands = recording(route, through)
    inputs = root / "commands.txt"
    if (
        evidence["parameters"] != case
        or evidence["environment"] != ENVIRONMENT
        or type(evidence["capture_only"]) is not bool
        or evidence["track_sha256"] != case["track_sha256"]
        or evidence["files"][route.name] != digest(route)
        or evidence["files"][inputs.name] != digest(inputs)
        or inputs.read_text() != "\n".join(commands) + "\n"
    ):
        raise ValueError("recording, commands or run settings changed")
    if not evidence["openbof"] or not all(
        re.fullmatch(r"[a-f0-9]{64}", evidence["files"][key])
        for key in ("openbof", "game.so", "game_session.so", "libbof3_transition.so")
    ):
        raise ValueError("missing build identity")
    for key in ("decomp", "enhanced"):
        if not re.fullmatch(r"[0-9a-f]{40}", evidence["provider"][key]):
            raise ValueError(f"missing provider identity for {key}")
    trials = evidence["trials"]
    if (
        evidence["exact"] is not True
        or evidence["repeatable"] is not True
        or len(trials) < 2
        or any(t != trials[0] for t in trials)
    ):
        raise ValueError("requires at least two identical, exact trials")
    for index, trial in enumerate(trials):
        out = root / str(index)
        if evidence.get("traced", False) != ("enhanced.tsv" in trial["outputs"]):
            raise ValueError("missing or unexpected image trace")
        if trial["flat_route"] != evidence["files"][route.name]:
            raise ValueError("recorded Enhanced input changed")
        audit_trial(out, case, commands, trial)
    print(f"{path} passed {len(trials)} trials on {evidence['openbof']}")


def audit(paths: list[Path], route: Path | None = None) -> int:
    if str(ROOT / "tools") not in sys.path:
        sys.path.insert(0, str(ROOT / "tools"))
    failed = False
    for path in paths:
        try:
            audit_file(path, route)
        except (
            AttributeError,
            KeyError,
            ValueError,
            TypeError,
            IndexError,
            OSError,
            EOFError,
            wave.Error,
            zlib.error,
            struct.error,
        ) as error:
            print(f"{path} failed: {error}", file=sys.stderr)
            failed = True
    return int(failed)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "replay", type=Path, nargs="?", help="Enhanced-compatible .replay file"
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
    parser.add_argument("--build", type=Path, default=ROOT / "build/linux-game")
    parser.add_argument(
        "--enhanced-bin",
        type=Path,
        default=ROOT.parent / "enhanced/build/linux-x64/bin/bof3-enhanced",
    )
    parser.add_argument("--out", type=Path, default=ROOT / "build/port/replays")
    parser.add_argument("--trials", type=int, default=2)
    parser.add_argument(
        "--trace-build",
        type=Path,
        help="directory created by transition/trace/build.py",
    )
    parser.add_argument(
        "--capture-only", action="store_true", help="Present only at shot markers"
    )
    parser.add_argument(
        "--through",
        metavar="SHOT",
        help="Stop at the named shot marker; partial runs have no full PCM or card baseline",
    )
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
    if not args.disc or args.trials < 1 or bool(case.get("cards")) != bool(args.cards):
        parser.error(
            "provide the USA CUE, positive trial count, and --cards only for a saved start"
        )
    args.disc = Path(resolve_disc(str(args.disc)))
    args.enhanced_bin = args.enhanced_bin.resolve()
    args.build = args.build.resolve()
    try:
        args.disc, bins = cue_tracks(args.disc)
        tracks = [digest(track) for track in bins]
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
    if tracks != case["track_sha256"]:
        parser.error("USA CUE track hashes differ from the replay")
    lib = args.build / "lib"
    cache = (args.build / "CMakeCache.txt").read_text()
    match = re.search(r"^BOF3_SESSION_LIBRARY:FILEPATH=(.+)$", cache, re.MULTILINE)
    provider = (
        Path(match[1]) if match else args.build / "campaign/libbof3_transition.so"
    )
    if not provider.is_file():
        parser.error("run make game before replaying")
    with (provider.parent / "retirement.tsv").open() as manifest:
        pins = next(csv.DictReader(manifest, delimiter="\t"), None)
        if not pins:
            parser.error("missing runtime pin inventory")
    if args.trace_build:
        if "residency" not in case:
            parser.error("a trace comparison requires recorded residency events")
        args.trace_build = args.trace_build.resolve()
        args.enhanced_bin = args.trace_build / "enhanced/bof3-enhanced"
        provider = args.trace_build / "openbof/libbof3_transition.so"
        if not (provider.is_file() and args.enhanced_bin.is_file()):
            parser.error("missing instrumented binaries")
    args.out.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix=route.stem + "-", dir=args.out.resolve()))
    inputs = root / "commands.txt"
    inputs.write_text("\n".join(commands) + "\n")
    files = [
        args.build / "bin/openbof",
        lib / "game.so",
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
        "through": args.through,
        "capture_only": args.capture_only,
        "traced": bool(args.trace_build),
        "environment": ENVIRONMENT,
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
    partial = f" partial-through={args.through}" if args.through else ""
    print(f"{root} repeatable={evidence['repeatable']} exact={exact}{partial}")
    return int(not repeatable or not exact)


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise SystemExit(f"replay failed: {error}") from error
