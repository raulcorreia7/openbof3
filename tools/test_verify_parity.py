"""Regression checks for route timing and differential evidence."""

import json
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import verify_parity as parity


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
