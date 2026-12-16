"""Regression checks for route timing and differential evidence."""

import json
import subprocess
import sys
import tempfile
import unittest
import wave
from pathlib import Path
from unittest.mock import patch

import verify_parity as parity

REPLAY_TOOLS = Path(__file__).resolve().parent.parent / "games/bof3/tools"
if str(REPLAY_TOOLS) not in sys.path:
    sys.path.insert(0, str(REPLAY_TOOLS))
import replay as replay_tool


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
        route = parity.expand_enhanced_route(self.route)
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
                parity.expand_enhanced_route(self.route)

    def test_native_recording_preserves_the_rules_header(self):
        raw = "# bof3-replay-v1 vanilla=true\n# shot 18 title menu\nat 5 hold start for 2\n"
        self.route.write_text(raw)
        self.assertEqual(
            parity.expand_enhanced_route(self.route),
            parity.Route(raw, [], {"title": "18"}),
        )
        self.route.write_text(raw + "# shot 19 title field\n")
        with self.assertRaises(ValueError):
            parity.expand_enhanced_route(self.route)

    def test_fresh_pairs_and_one_frame_per_command(self):
        self.route.write_text("wait image menu\nwait vblanks 4\nshot title\n")
        self.script.write_text("none 10\nnone 4 title\n")
        args = [
            "--out",
            str(self.out),
            "--strict",
            "--enhanced-route",
            str(self.route),
            "--enhanced-frames",
            "14",
            "--openbof-script",
            str(self.script),
        ]
        left = self.out / "enhanced" / "shot-14.png"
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
                    parity.encode_png_rgba(left, 4, 3, pixels)
            else:
                self.assertEqual(cmd[cmd.index("--size") + 1], "1280x960")
                tick = 13 if case == "mistimed" else 14
                output = f"FRAME mode=Title ticks={tick}\n" * (
                    1 if case == "incomplete" else 2
                )
                if case != "stale":
                    parity.encode_png_rgba(right, 4, 3, pixels)
                if case == "extra":
                    parity.encode_png_rgba(right.with_name("extra.png"), 4, 3, pixels)
            return subprocess.CompletedProcess(cmd, 0, output, "")

        with patch.object(subprocess, "run", side_effect=capture):
            for case in ("match", "mistimed", "stale", "incomplete", "extra"):
                with self.subTest(case=case):
                    self.assertEqual(parity.main(args), int(case != "match"))
                    report = json.loads((self.out / "summary.json").read_text())
                    self.assertEqual(report["ok"], case == "match")
                    self.assertEqual(len(report["comparisons"]), int(case != "stale"))

    def test_stream_length_and_first_difference(self):
        samples = bytes.fromhex("0001fffe") * 17000
        with wave.open(str(self.out / "enhanced.wav"), "wb") as wav:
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
                parity.compare_audio(self.out, 44100)["first_different_frame"], frame
            )
        with self.assertRaises(ValueError):
            parity.compare_audio(self.out, 48000)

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
                    parity.encode_png_rgba(shot, 4, 3, pixels)
                    return subprocess.CompletedProcess(cmd, 0, out_text, "")

                with patch.object(subprocess, "run", side_effect=fake_openbof):
                    rc = parity.main(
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
                replay_tool.VANILLA,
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
            replay_tool.recording(rec)

        # check_client_timeline catches non-increasing ticks and spurious intermediate area loads.
        case = {"ticks": 20, "images": [[1, "exe/a"], [10, "emi/b"]]}
        self.assertEqual(
            replay_tool.check_client_timeline(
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
                self.assertTrue(replay_tool.check_client_timeline(observed, case))

    def test_unloads_can_expose_an_older_resident_image(self):
        case = {"ticks": 20, "images": [[1, "a"], [3, "b"], [5, "c"]]}
        start = [[1, "a", 0], [3, "b", 0], [5, "c", 0], [10, "b", 0]]
        self.assertFalse(
            replay_tool.check_client_timeline([*start, [20, "a", 0]], case)
        )
        self.assertTrue(replay_tool.check_client_timeline([*start, [20, "c", 0]], case))
        # The Dauna boss and Camp diary use this form of return.
        with patch.object(
            subprocess, "run", side_effect=AssertionError("unexpected gameplay")
        ):
            self.assertEqual(
                replay_tool.preflight(sorted(replay_tool.REPLAYS.glob("*.replay"))), 0
            )

    def test_offline_review_uses_original_pixels_and_marker_ticks(self):
        case = {"markers": {"entry": [12, "a"]}, "dimensions": [4, 3]}
        left = "enhanced/shot-12.png"
        right = "openbof/entry.png"
        pair = {
            "openbof": right,
            "enhanced": left,
            "openbof_tick": "12",
            "enhanced_tick": 12,
            "identical": True,
        }
        shots = [{"vblank": 12, "path": left}]

        def review(*pairs):
            replay_tool.audit_captures(
                self.out, case, {left: "", right: ""}, shots, list(pairs)
            )

        for filename in (left, right):
            parity.encode_png_rgba(self.out / filename, 4, 3, bytes(48))
        review(pair)
        for pairs in (
            [],
            [pair, pair],
            [dict(pair, enhanced_tick=13, openbof_tick="13")],
        ):
            with self.assertRaises(ValueError):
                review(*pairs)
        for width, height, pixels in [(4, 3, bytes(47) + b"\x01"), (3, 4, bytes(48))]:
            parity.encode_png_rgba(self.out / right, width, height, pixels)
            with self.assertRaises(ValueError):
                review(pair)
        (self.out / right).write_bytes(b"corrupt")
        with self.assertRaises(ValueError):
            review(pair)

    def test_standalone_pairs_compare_source_pixels(self):
        left, right = self.out / "left.png", self.out / "right.png"
        args = ["--out", str(self.out), "--strict", "--pairs", f"shot={left}:{right}"]
        pixels = bytearray([0, 0, 0, 255]) * (640 * 480)
        parity.encode_png_rgba(left, 640, 480, pixels)
        self.assertEqual(parity.main(args), 1)
        parity.encode_png_rgba(right, 640, 480, pixels)
        self.assertEqual(parity.main(args), 0)
        pixels[4] = 1  # Outside the reduced 320x240 comparison grid.
        parity.encode_png_rgba(right, 640, 480, pixels)
        self.assertEqual(parity.main(args), 1)


if __name__ == "__main__":
    unittest.main()
