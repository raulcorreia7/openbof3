"""Regression checks for route timing and differential evidence."""

import argparse
import contextlib
import io
import json
import subprocess
import sys
import tempfile
import unittest
import wave
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

REPLAY_TOOLS = Path(__file__).resolve().parents[2] / "games/bof3/tools"
if str(REPLAY_TOOLS) not in sys.path:
    sys.path.insert(0, str(REPLAY_TOOLS))
import image_trace
from parity.checks import compare_audio, compare_oracle_traces
from parity.cli import main as parity_main
from parity.png import encode_png_rgba
from parity.route import Route, expand_reference_route
from replay_runner import trial as replay_trial
from replay_runner.audit import audit_captures
from replay_runner.cli import main as replay_main
from replay_runner.model import REPLAYS, VANILLA
from replay_runner.recording import (
    check_client_timeline,
    recording,
    resident_top_at,
)
from replay_runner.trial import play, preflight, trial_result


def replay_file(
    *,
    ticks: int,
    shots: list[tuple[int, str, str]],
    images: list | None = None,
    residency: list | None = None,
) -> str:
    lines = [
        VANILLA,
        "# version = 1",
        '# serial = "SLUS-00422"',
        f'# track_sha256 = ["{"a" * 64}", "{"a" * 64}"]',
        "# tick_rate = [53693175, 897619]",
        "# soak_seed = 0",
        "# dimensions = [1280, 960]",
        "# audio_rate = 44100",
        f"# ticks = {ticks}",
        f'# pcm_sha256 = "{"b" * 64}"',
        '# start = "blank"',
    ]
    if images is not None:
        lines.append(f"# images = {json.dumps(images)}")
    if residency is not None:
        lines.append(f"# residency = {json.dumps(residency)}")
    for tick, label, area in shots:
        lines.append(f"# shot {tick} {label} {area}")
    return "\n".join(lines) + "\n"


class ParityTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.out = Path(temp.name)
        self.route = self.out / "route.txt"
        self.script = self.out / "script.txt"

    def test_includes_preserve_input_and_advance_shots(self):
        (self.out / "part.txt").write_text(
            'require fast-cd-load fast-story\nstep "Path #1"\ntap cross\nrelease cross\n'
        )
        self.route.write_text(
            "wait until image menu timeout 60\ninclude part\ninclude part\n"
            "walk right for 4\npress cross every 10 for 30\nshot menu\n"
            "at 90 hold start for 2\nshot absolute\nwalk left until display 2\nshot field\n"
        )
        route = expand_reference_route(self.route)
        self.assertEqual(route.flags, ["--fast-cd-load", "--fast-story"])
        self.assertEqual(
            route.flat.count('step "Path #1"\ntap cross\nrelease cross'), 2
        )
        self.assertIn("at 90 hold start for 2", route.flat)
        self.assertEqual(
            route.shots,
            {"menu": "image:menu+50", "absolute": "92", "field": "display:2+0"},
        )
        for invalid in (
            "include route",
            "require unknown",
            "press cross every 8 until image menu\nshot unknown",
        ):
            self.route.write_text(invalid)
            with self.assertRaises(ValueError):
                expand_reference_route(self.route)

    def test_native_recording_preserves_the_rules_header(self):
        raw = "# bof3-replay-v1 vanilla=true\n# shot 18 title menu\nat 5 hold start for 2\n"
        self.route.write_text(raw)
        self.assertEqual(
            expand_reference_route(self.route),
            Route(raw, [], {"title": "18"}),
        )
        self.route.write_text(raw + "# shot 19 title field\n")
        with self.assertRaises(ValueError):
            expand_reference_route(self.route)

    def test_fresh_pairs_and_one_frame_per_command(self):
        self.route.write_text("wait image menu\nwait vblanks 4\nshot title\n")
        self.script.write_text("none 10\nnone 4 title\n")
        args = [
            "--out",
            str(self.out),
            "--strict",
            "--reference-bin",
            str(self.out / "reference-exe"),
            "--reference-route",
            str(self.route),
            "--reference-frames",
            "14",
            "--openbof-script",
            str(self.script),
        ]
        left = self.out / "reference" / "shot-14.png"
        right = self.out / "openbof" / "title.png"
        pixels = bytes([0, 0, 0, 255]) * 12

        def capture(cmd, **kwargs):
            output = ""
            if "--report" in cmd:
                self.assertEqual(cmd[cmd.index("--shot") + 1], "image:menu+4")
                shot = {"at": "image:menu+4", "path": str(left), "vblank": 14}
                (left.parent / "report.json").write_text(
                    json.dumps({"artifacts": {"shots": [shot]}})
                )
                if case != "stale":
                    encode_png_rgba(left, 4, 3, pixels)
            else:
                self.assertEqual(cmd[cmd.index("--size") + 1], "1280x960")
                tick = 13 if case == "mistimed" else 14
                output = f"FRAME mode=Title ticks={tick}\n" * (
                    1 if case == "incomplete" else 2
                )
                if case != "stale":
                    encode_png_rgba(right, 4, 3, pixels)
                if case == "extra":
                    encode_png_rgba(right.with_name("extra.png"), 4, 3, pixels)
            return subprocess.CompletedProcess(cmd, 0, output, "")

        with patch.object(subprocess, "run", side_effect=capture):
            for case in ("match", "mistimed", "stale", "incomplete", "extra"):
                with self.subTest(case=case):
                    self.assertEqual(parity_main(args), int(case != "match"))
                    report = json.loads((self.out / "summary.json").read_text())
                    self.assertEqual(report["ok"], case == "match")
                    self.assertEqual(len(report["comparisons"]), int(case != "stale"))

    def test_stream_length_and_first_difference(self):
        samples = bytes.fromhex("0001fffe") * 17000
        with wave.open(str(self.out / "reference.wav"), "wb") as wav:
            wav.setparams((2, 2, 44100, 0, "NONE", "not compressed"))
            wav.writeframes(samples)
        for data, frame in (
            (samples, None),
            (samples[:-4], 16999),
            (samples + b"1234", 17000),
            (samples[:-1] + b"x", 16999),
        ):
            (self.out / "openbof.pcm").write_bytes(data)
            self.assertEqual(
                compare_audio(self.out, 44100)["first_different_frame"], frame
            )
        with self.assertRaises(ValueError):
            compare_audio(self.out, 48000)

    def test_frame_parser_rejects_malformed_missing_or_backwards_ticks(self):
        self.script.write_text("none 10\nnone 4 title\n")
        shot = self.out / "openbof/title.png"
        pixels = bytes([0, 0, 0, 255]) * 12
        for tag, stdout in (
            ("no_session_stubs", "FRAME mode=Session ticks=10\n"),
            ("duplicate_key", "FRAME mode=Session ticks=10 ticks=10 stubs=0\n"),
            ("wrong_boundary", "FRAME mode=Session ticks=9 stubs=0\n"),
            ("missing_ticks", "FRAME mode=Title\nFRAME mode=Title ticks=14\n"),
            (
                "malformed_tok",
                "FRAME mode=Title badtok ticks=10\nFRAME mode=Title ticks=14\n",
            ),
            (
                "backwards_ticks",
                "FRAME mode=Title ticks=15\nFRAME mode=Title ticks=14\n",
            ),
            (
                "wrong_shot_field",
                "FRAME mode=Title ticks=10\nFRAME mode=Title ticks=14 shot=other\n",
            ),
            (
                "bare_frame",
                "FRAME\nFRAME mode=Title ticks=10\nFRAME mode=Title ticks=14\n",
            ),
        ):
            with self.subTest(case=tag):

                def fake_openbof(cmd, *, out_text=stdout, **kwargs):
                    encode_png_rgba(shot, 4, 3, pixels)
                    return subprocess.CompletedProcess(cmd, 0, out_text, "")

                with patch.object(subprocess, "run", side_effect=fake_openbof):
                    rc = parity_main(
                        [
                            "--out",
                            str(self.out),
                            "--strict",
                            "--openbof-script",
                            str(self.script),
                        ]
                    )
                self.assertEqual(rc, 1)
                summary = json.loads((self.out / "summary.json").read_text())
                self.assertTrue(summary["openbof"]["frame_errors"])

    def test_replay_strict_timeline_and_duplicate_image_ticks(self):
        # recording() rejects duplicate image ticks.
        raw = "\n".join(
            [
                VANILLA,
                "# version = 1",
                '# serial = "SLUS-00422"',
                "# tick_rate = [53693175, 897619]",
                "# soak_seed = 0",
                "# dimensions = [1280, 960]",
                "# audio_rate = 44100",
                f'# track_sha256 = ["{"a" * 64}", "{"a" * 64}"]',
                "# ticks = 20",
                f'# pcm_sha256 = "{"b" * 64}"',
                '# start = "blank"',
                '# images = [[1, "exe/a"], [10, "emi/a"], [10, "emi/b"]]',
                "# shot 20 s emi/b",
                "at 5 hold start for 2",
            ]
        )
        rec = self.out / "dup.replay"
        rec.write_text(raw + "\n")
        with self.assertRaises(ValueError):
            recording(rec)

        # check_client_timeline catches non-increasing ticks and spurious intermediate area loads.
        case = {"ticks": 20, "images": [[1, "exe/a"], [10, "emi/b"]]}
        self.assertEqual(
            check_client_timeline(
                [[1, "exe/a", 0], [5, "exe/a", 0], [10, "emi/b", 0], [20, "emi/b", 0]],
                case,
            ),
            [],
        )
        for tag, observed in (
            (
                "duplicate_tick",
                [[1, "exe/a", 0], [10, "emi/b", 0], [10, "emi/b", 0], [20, "emi/b", 0]],
            ),
            (
                "spurious_intermediate",
                [
                    [1, "exe/a", 0],
                    [5, "emi/wrong", 0],
                    [10, "emi/b", 0],
                    [20, "emi/b", 0],
                ],
            ),
            (
                "missing_transition_tick",
                [[1, "exe/a", 0], [12, "emi/b", 0], [20, "emi/b", 0]],
            ),
            ("nonzero_stub", [[1, "exe/a", 0], [10, "emi/b", 1], [20, "emi/b", 0]]),
        ):
            with self.subTest(timeline=tag):
                self.assertTrue(check_client_timeline(observed, case))

    def test_partial_recording_stops_at_marker_and_keeps_command_prefix(self):
        route = REPLAYS / "save-and-load.replay"
        full_case, full_commands = recording(route)
        case, commands = recording(route, through="yraall")
        self.assertEqual(case["ticks"], 48500)
        self.assertEqual(case["through"], "yraall")
        self.assertIsNone(case["pcm_sha256"])
        self.assertIsNone(case["final_cards"])
        self.assertEqual(case["markers"]["yraall"], [48500, "emi/world00/area033/13"])
        self.assertNotIn("mcneil", case["markers"])
        self.assertEqual(
            case["images"],
            [event for event in full_case["images"] if event[0] <= 48500],
        )
        self.assertEqual(case["track_sha256"], full_case["track_sha256"])
        prefix, elapsed = [], 0
        for command in full_commands:
            prefix.append(command)
            elapsed += int(command.split()[1])
            if elapsed == 48500:
                break
        self.assertEqual(commands, prefix)
        self.assertEqual(commands[-1].split()[-1], "yraall")
        with self.assertRaises(ValueError):
            recording(route, through="missing")
        with (
            patch.object(
                sys,
                "argv",
                ["replay.py", "save-and-load", "--preflight", "--through", "yraall"],
            ),
            contextlib.redirect_stdout(io.StringIO()) as output,
        ):
            self.assertEqual(replay_main(), 0)
        self.assertIn("partial through yraall 48500 ticks", output.getvalue())

    def test_partial_run_uses_marker_boundary_and_exact_comparisons(self):
        route = REPLAYS / "save-and-load.replay"
        case, _ = recording(route, through="yraall")
        args = argparse.Namespace(
            disc=self.out / "disc.cue",
            cards=None,
            reference_bin=self.out / "reference-exe",
            build=self.out / "build",
            capture_only=False,
            trace_build=None,
        )
        seen = {}

        def fake_run(cmd, **kwargs):
            seen["cmd"] = cmd
            return subprocess.CompletedProcess(cmd, 0, "", "")

        with (
            patch.object(subprocess, "run", side_effect=fake_run),
            patch.object(replay_trial, "trial_result", return_value={"failures": []}),
        ):
            play(args, case, self.out / "trial", route, self.out / "commands.txt")
        cmd = seen["cmd"]
        self.assertEqual(cmd[cmd.index("--reference-frames") + 1], "48500")
        self.assertEqual(
            cmd[cmd.index("--reference-shots") + 1],
            ",".join(str(tick) for tick, _ in case["markers"].values()),
        )

        out = self.out / "verified"
        reference_dir = out / "reference"
        profile = out / "openbof/profile"
        for folder in (reference_dir / "saves", profile / "saves"):
            folder.mkdir(parents=True)
            for port in (1, 2):
                (folder / f"card{port}.mcr").write_bytes(b"blank")
        (reference_dir / "route_raw.txt").write_bytes(b"route\n")
        tops = case["resident_tops"]
        observed = [
            [tick, resident_top_at(tops, tick), 0]
            for tick in sorted({case["ticks"], *(t for t, _ in tops)})
        ]
        summary = {
            "failures": [],
            "comparisons": [],
            "audio": {
                "rate": 44100,
                "frames": 1234,
                "reference_sha256": "c" * 64,
                "openbof_sha256": "c" * 64,
                "first_different_frame": None,
            },
            "openbof": {"timeline": observed, "checkpoints": {}},
        }
        reference = {
            "seed": case["soak_seed"],
            "vblanks": case["ticks"],
            "stubs": 0,
            "low_reads": 0,
            "status": 0,
            "images": [
                {"vblank": tick, "image": area} for tick, area in case["images"]
            ],
        }
        (out / "summary.json").write_text(json.dumps(summary))
        (reference_dir / "report.json").write_text(json.dumps(reference))
        result = trial_result(out, case)
        self.assertEqual(result["failures"], [])
        self.assertEqual(result["audio"]["openbof_sha256"], "c" * 64)
        stale = [list(row) for row in observed]
        stale[-1][1] = "stale/area"
        summary["openbof"]["timeline"] = stale
        (out / "summary.json").write_text(json.dumps(summary))
        self.assertTrue(trial_result(out, case)["failures"])
        summary["openbof"]["timeline"] = observed
        (out / "summary.json").write_text(json.dumps(summary))
        (reference_dir / "saves/card1.mcr").write_bytes(b"changed")
        self.assertTrue(trial_result(out, case)["failures"])
        (reference_dir / "saves/card1.mcr").write_bytes(b"blank")
        summary["audio"]["first_different_frame"] = 4
        (out / "summary.json").write_text(json.dumps(summary))
        self.assertTrue(trial_result(out, case)["failures"])

    def test_event_residency_same_tick_operations_and_derived_fields(self):
        events = [
            [1, "+exe/a"],
            [5, "+emi/b"],
            [10, "-emi/b"],
            [10, "+emi/c"],
            [10, "-emi/c"],
            [10, "+emi/b"],
            [15, "-exe/a"],
        ]
        route = self.out / "residency.replay"
        route.write_text(
            replay_file(
                ticks=20,
                residency=events,
                shots=[(12, "mid", "emi/b"), (20, "end", "emi/b")],
            )
        )
        case, commands = recording(route)
        self.assertEqual(case["residency"], events)
        self.assertEqual(
            case["images"],
            [[1, "exe/a"], [5, "emi/b"], [10, "emi/c"]],
        )
        self.assertEqual(
            case["resident_tops"],
            [[1, "exe/a"], [5, "emi/b"], [10, "emi/b"], [15, "emi/b"]],
        )
        elapsed, ticks = 0, []
        for command in commands:
            elapsed += int(command.split()[1])
            ticks.append(elapsed)
        self.assertEqual(ticks, [1, 5, 10, 12, 15, 20])
        self.assertEqual(case["markers"], {"mid": [12, "emi/b"], "end": [20, "emi/b"]})

    def test_event_residency_rejects_invalid_traces(self):
        cases = {
            "empty": [],
            "first_tick": [[2, "+a"]],
            "backwards": [[1, "+a"], [4, "+b"], [3, "+c"]],
            "missing_prefix": [[1, "a"]],
            "empty_area": [[1, "+"]],
            "space_in_area": [[1, "+a b"]],
            "non_string_op": [[1, 7]],
            "repeat_activation": [[1, "+a"], [2, "+a"]],
            "same_tick_repeat": [[1, "+a"], [1, "+a"]],
            "invalid_removal": [[1, "+a"], [2, "-b"]],
            "empty_stack": [[1, "+a"], [2, "-a"]],
            "same_tick_empty_stack": [[1, "+a"], [1, "-a"]],
            "tick_bool": [[True, "+a"]],
            "tick_zero": [[0, "+a"]],
            "tick_beyond": [[1, "+a"], [21, "-a"]],
            "event_shape": [[1, "+a", "extra"]],
        }
        for tag, events in cases.items():
            with self.subTest(trace=tag):
                route = self.out / f"{tag}.replay"
                route.write_text(
                    replay_file(ticks=20, residency=events, shots=[(20, "end", "a")])
                )
                with self.assertRaises(ValueError):
                    recording(route)
        both = self.out / "both.replay"
        both.write_text(
            replay_file(
                ticks=20,
                residency=[[1, "+a"]],
                images=[[1, "a"]],
                shots=[(20, "end", "a")],
            )
        )
        with self.assertRaises(ValueError):
            recording(both)
        neither = self.out / "neither.replay"
        neither.write_text(replay_file(ticks=20, shots=[(20, "end", "a")]))
        with self.assertRaises(ValueError):
            recording(neither)

    def test_event_residency_markers_require_current_top(self):
        stale = self.out / "stale.replay"
        stale.write_text(
            replay_file(
                ticks=20,
                residency=[[1, "+a"], [5, "+b"]],
                shots=[(6, "behind", "a")],
            )
        )
        with self.assertRaises(ValueError):
            recording(stale)
        reveal = self.out / "reveal.replay"
        reveal.write_text(
            replay_file(
                ticks=20,
                residency=[[1, "+a"], [5, "+b"], [8, "-b"]],
                shots=[(10, "back", "a"), (20, "end", "a")],
            )
        )
        case, _ = recording(reveal)
        self.assertEqual(case["resident_tops"], [[1, "a"], [5, "b"], [8, "a"]])
        self.assertEqual(case["markers"]["back"], [10, "a"])

    def test_event_residency_timeline_requires_exact_tops_and_all_events(self):
        route = self.out / "timeline.replay"
        route.write_text(
            replay_file(
                ticks=20,
                residency=[[1, "+a"], [3, "+b"], [5, "-b"], [8, "-a"], [8, "+c"]],
                shots=[(20, "end", "c")],
            )
        )
        case, _ = recording(route)
        self.assertEqual(
            case["resident_tops"],
            [[1, "a"], [3, "b"], [5, "a"], [8, "c"]],
        )
        good = [
            [1, "a", 0],
            [2, "a", 0],
            [3, "b", 0],
            [4, "b", 0],
            [5, "a", 0],
            [6, "a", 0],
            [8, "c", 0],
            [20, "c", 0],
        ]
        self.assertEqual(check_client_timeline(good, case), [])
        self.assertTrue(
            check_client_timeline([row for row in good if row[0] != 5], case)
        )
        for tick, image, stubs in [(4, "a", 0), (6, "b", 0), (8, "a", 0), (8, "c", 1)]:
            observed = [[tick, image, stubs] if row[0] == tick else row for row in good]
            with self.subTest(tick=tick, image=image, stubs=stubs):
                self.assertTrue(check_client_timeline(observed, case))

    def test_paired_traces_validate_order_and_all_observer_fields(self):
        ref, client = self.out / "ref.tsv", self.out / "client.tsv"
        first = "1\tactivate\texe/a\t1\t-\t-\texe/a\n"
        second = "2\tactivate\temi/b\t1\texe/a\temi/b\texe/a\temi/b\n"
        last = "2\tevict\temi/b\t0\texe/a\t-\texe/a\n"
        trace = first + second + last
        ref.write_text(trace)
        client.write_text(trace)
        events = image_trace.compare(ref, client)
        self.assertEqual(events, [[1, "+exe/a"], [2, "+emi/b"], [2, "-emi/b"]])
        route = self.out / "paired.replay"
        route.write_text(
            replay_file(ticks=2, residency=events, shots=[(2, "now", "exe/a")])
        )
        case, _ = recording(route)
        self.assertEqual(case["images"], [[1, "exe/a"], [2, "emi/b"]])
        self.assertEqual(case["resident_tops"], [[1, "exe/a"], [2, "exe/a"]])
        client.write_text(trace.replace("1\texe/a\temi/b", "0\texe/a\temi/b"))
        with self.assertRaises(ValueError):
            image_trace.compare(ref, client)
        for malformed in (
            "",
            first + first,
            second,
            first.replace("1", "0", 1),
            first + last,
            first + second.replace("exe/a\temi/b\n", "emi/b\texe/a\n"),
            first.replace("exe/a", "bad name"),
        ):
            with self.subTest(row=malformed), self.assertRaises(ValueError):
                ref.write_text(malformed)
                client.write_text(malformed)
                image_trace.compare(ref, client)

    def test_event_residency_partial_through_crops_events_and_tops(self):
        events = [
            [1, "+exe/a"],
            [4, "+emi/b"],
            [4, "-emi/b"],
            [8, "-exe/a"],
            [8, "+emi/c"],
            [12, "+emi/d"],
        ]
        route = self.out / "partial-residency.replay"
        route.write_text(
            replay_file(
                ticks=20,
                residency=events,
                shots=[
                    (6, "mid", "exe/a"),
                    (8, "same", "emi/c"),
                    (10, "late", "emi/c"),
                    (20, "end", "emi/d"),
                ],
            )
        )
        full, full_commands = recording(route)
        self.assertEqual(
            full["resident_tops"],
            [[1, "exe/a"], [4, "exe/a"], [8, "emi/c"], [12, "emi/d"]],
        )
        self.assertEqual(
            full["images"],
            [[1, "exe/a"], [4, "emi/b"], [8, "emi/c"], [12, "emi/d"]],
        )
        part, commands = recording(route, through="late")
        self.assertEqual(part["ticks"], 10)
        self.assertEqual(part["through"], "late")
        self.assertIsNone(part["pcm_sha256"])
        self.assertIsNone(part["final_cards"])
        self.assertEqual(set(part["markers"]), {"mid", "same", "late"})
        self.assertEqual(part["residency"], events[:5])
        self.assertEqual(
            part["resident_tops"],
            [[1, "exe/a"], [4, "exe/a"], [8, "emi/c"]],
        )
        self.assertEqual(
            part["images"],
            [[1, "exe/a"], [4, "emi/b"], [8, "emi/c"]],
        )
        self.assertEqual(commands, full_commands[: len(commands)])
        self.assertEqual(sum(int(c.split()[1]) for c in commands), 10)
        self.assertEqual(commands[-1].split()[-1], "late")
        elapsed, ticks = 0, []
        for command in commands:
            elapsed += int(command.split()[1])
            ticks.append(elapsed)
        self.assertEqual(ticks, [1, 4, 6, 8, 10])
        same, same_commands = recording(route, through="same")
        self.assertEqual(same["ticks"], 8)
        self.assertEqual(
            same["resident_tops"], [[1, "exe/a"], [4, "exe/a"], [8, "emi/c"]]
        )
        self.assertEqual(same["images"], [[1, "exe/a"], [4, "emi/b"], [8, "emi/c"]])
        self.assertEqual(set(same["markers"]), {"mid", "same"})
        self.assertEqual(sum(int(c.split()[1]) for c in same_commands), 8)
        self.assertEqual(same_commands[-1].split()[-1], "same")
        with self.assertRaises(ValueError):
            recording(route, through="missing")

    def test_unloads_can_expose_an_older_resident_image(self):
        case = {"ticks": 20, "images": [[1, "a"], [3, "b"], [5, "c"]]}
        start = [[1, "a", 0], [3, "b", 0], [5, "c", 0], [10, "b", 0]]
        self.assertFalse(check_client_timeline([*start, [20, "a", 0]], case))
        self.assertTrue(check_client_timeline([*start, [20, "c", 0]], case))
        # The Dauna boss and Camp diary use this form of return.
        with patch.object(
            subprocess, "run", side_effect=AssertionError("unexpected gameplay")
        ):
            self.assertEqual(preflight(sorted(REPLAYS.glob("*.replay"))), 0)

    def test_offline_review_uses_original_pixels_and_marker_ticks(self):
        case = {"markers": {"entry": [12, "a"]}, "dimensions": [4, 3]}
        left = "reference/shot-12.png"
        right = "openbof/entry.png"
        pair = {
            "openbof": right,
            "reference": left,
            "openbof_tick": "12",
            "reference_tick": 12,
            "identical": True,
        }
        shots = [{"vblank": 12, "path": left}]

        def review(*pairs):
            audit_captures(self.out, case, {left: "", right: ""}, shots, list(pairs))

        for filename in (left, right):
            encode_png_rgba(self.out / filename, 4, 3, bytes(48))
        review(pair)
        for pairs in (
            [],
            [pair, pair],
            [dict(pair, reference_tick=13, openbof_tick="13")],
        ):
            with self.assertRaises(ValueError):
                review(*pairs)
        for width, height, pixels in [(4, 3, bytes(47) + b"\x01"), (3, 4, bytes(48))]:
            encode_png_rgba(self.out / right, width, height, pixels)
            with self.assertRaises(ValueError):
                review(pair)
        (self.out / right).write_bytes(b"corrupt")
        with self.assertRaises(ValueError):
            review(pair)

    def test_standalone_pairs_compare_source_pixels(self):
        left, right = self.out / "left.png", self.out / "right.png"
        args = ["--out", str(self.out), "--strict", "--pairs", f"shot={left}:{right}"]
        pixels = bytearray([0, 0, 0, 255]) * (640 * 480)
        encode_png_rgba(left, 640, 480, pixels)
        self.assertEqual(parity_main(args), 1)
        encode_png_rgba(right, 640, 480, pixels)
        self.assertEqual(parity_main(args), 0)
        pixels[4] = 1  # Outside the reduced 320x240 comparison grid.
        encode_png_rgba(right, 640, 480, pixels)
        self.assertEqual(parity_main(args), 1)

    def test_compare_oracle_traces_exact_and_float_tolerance(self):
        ref = [
            {"rng": 11, "area": "area024", "party_hp": [40], "x": 10.0, "z": 20.0},
            {"rng": 22, "area": "area024", "party_hp": [32], "x": 10.5, "z": 20.0},
        ]
        # Exact match and small float drift within epsilon both pass.
        close = [
            ref[0],
            {"rng": 22, "area": "area024", "party_hp": [32], "x": 10.505, "z": 19.995},
        ]
        self.assertTrue(compare_oracle_traces(ref, ref)["ok"])
        self.assertTrue(compare_oracle_traces(ref, close, pos_eps=0.01)["ok"])

        # Float drift above epsilon fails at the divergent tick.
        drift = [
            ref[0],
            {"rng": 22, "area": "area024", "party_hp": [32], "x": 10.6, "z": 20.0},
        ]
        diff = compare_oracle_traces(ref, drift, pos_eps=0.01)
        self.assertFalse(diff["ok"])
        self.assertEqual(diff["first_divergent_tick"], 1)
        self.assertEqual(diff["mismatches"][0]["field"], "x")

        # Exact-key divergence fails immediately at tick 0.
        bad_rng = [
            {"rng": 99, "area": "area024", "party_hp": [40], "x": 10.0, "z": 20.0},
            ref[1],
        ]
        diff2 = compare_oracle_traces(ref, bad_rng)
        self.assertFalse(diff2["ok"])
        self.assertEqual(diff2["first_divergent_tick"], 0)
        self.assertEqual(diff2["mismatches"][0]["field"], "rng")

    def test_headless_oracle_trace_determinism(self):
        repo = Path(__file__).resolve().parents[2]
        headless = repo / "build/linux-dev/bin/host_headless"
        game_lib = repo / "build/linux-dev/lib/game.so"
        pack_dir = repo / "games/bof3/packs/fast_start"
        if not (headless.exists() and game_lib.exists() and pack_dir.exists()):
            return
        t1 = self.out / "oracle_a.jsonl"
        t2 = self.out / "oracle_b.jsonl"
        for trace_path in (t1, t2):
            proc = subprocess.run(
                [
                    str(headless),
                    "--pack",
                    str(pack_dir),
                    "--game",
                    str(game_lib),
                    "--seed",
                    "4242",
                    "--ticks",
                    "15",
                    "--oracle-trace",
                    str(trace_path),
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(proc.returncode, 0, proc.stderr)
        frames_a = [
            json.loads(line)
            for line in t1.read_text(encoding="utf-8").splitlines()
            if line.strip()
        ]
        frames_b = [
            json.loads(line)
            for line in t2.read_text(encoding="utf-8").splitlines()
            if line.strip()
        ]
        self.assertEqual(len(frames_a), 15)
        self.assertEqual(len(frames_b), 15)
        diff = compare_oracle_traces(frames_a, frames_b)
        self.assertTrue(diff["ok"], diff)


if __name__ == "__main__":
    unittest.main()
