"""Unit tests for tools/check_target_profile.py."""

from __future__ import annotations

import importlib.util
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

TOOLS_DIR = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "check_target_profile", TOOLS_DIR / "check_target_profile.py"
)
assert SPEC and SPEC.loader
ctp = importlib.util.module_from_spec(SPEC)
sys.modules["check_target_profile"] = ctp
SPEC.loader.exec_module(ctp)


class CheckTargetProfileTests(unittest.TestCase):
    def test_named_profiles_and_custom_backward_compat(self) -> None:
        self.assertEqual(set(ctp.PROFILES), {"rpi3", "steamdeck", "low-end"})
        self.assertEqual(ctp.PROFILES["low-end"].cores, 2)
        self.assertEqual(ctp.PROFILES["low-end"].cpu_quota, "150%")
        self.assertEqual(ctp.PROFILES["low-end"].memory_max, "384M")
        self.assertEqual(ctp.PROFILES["low-end"].max_rss_mib, 192.0)

        # Named profile supplies defaults when flags are omitted.
        args_low = ctp.build_parser().parse_args(["--profile", "low-end"])
        low_cfg = ctp.resolve_settings(args_low)
        self.assertEqual(low_cfg["max_rss_mib"], 192.0)
        self.assertEqual(low_cfg["cpu_quota"], "150%")
        self.assertEqual(low_cfg["memory_max"], "384M")
        self.assertEqual(low_cfg["cores"], 2)

        # Existing Makefile flags remain 100% compatible and override defaults.
        args_rpi = ctp.build_parser().parse_args(
            [
                "--profile",
                "rpi3",
                "--taskset",
                "0-3",
                "--max-rss-mib",
                "300",
                "--",
                "echo",
                "hi",
            ]
        )
        rpi_cfg = ctp.resolve_settings(args_rpi)
        self.assertEqual(rpi_cfg["max_rss_mib"], 300.0)
        self.assertEqual(args_rpi.taskset, "0-3")

        # Unknown/custom profile names still work cleanly with explicit flags.
        args_custom = ctp.build_parser().parse_args(
            ["--profile", "custom", "--max-rss-mib", "128", "--max-glibc", "2.39"]
        )
        custom_cfg = ctp.resolve_settings(args_custom)
        self.assertEqual(custom_cfg["max_rss_mib"], 128.0)
        self.assertEqual(custom_cfg["max_glibc"], "2.39")
        self.assertEqual(custom_cfg["cores"], 0)

    def test_systemd_scope_and_taskset_fallback(self) -> None:
        with (
            mock.patch.object(ctp.sys, "platform", "linux"),
            mock.patch.object(ctp.shutil, "which", return_value="/usr/bin/taskset"),
            mock.patch.object(ctp, "_affinity_spec", return_value="0-1"),
            mock.patch.object(ctp, "_systemd_scope_usable", return_value=True),
        ):
            wrapped, labels = ctp.wrap_command(
                ["app"],
                cpu_quota="150%",
                memory_max="384M",
                cores=2,
            )
        self.assertEqual(
            wrapped,
            [
                "systemd-run",
                "--user",
                "--scope",
                "--quiet",
                "-p",
                "CPUQuota=150%",
                "-p",
                "MemoryMax=384M",
                "--",
                "taskset",
                "-c",
                "0-1",
                "app",
            ],
        )
        self.assertEqual(len(labels), 2)

        # Graceful fallback to taskset when systemd user scope is unavailable.
        with (
            mock.patch.object(ctp.sys, "platform", "linux"),
            mock.patch.object(ctp.shutil, "which", return_value="/usr/bin/taskset"),
            mock.patch.object(ctp, "_affinity_spec", return_value="0-3"),
            mock.patch.object(ctp, "_systemd_scope_usable", return_value=False),
        ):
            wrapped_fb, labels_fb = ctp.wrap_command(
                ["app"],
                taskset="0-3",
                cpu_quota="200%",
                memory_max="512M",
                cores=4,
            )
        self.assertEqual(wrapped_fb, ["taskset", "-c", "0-3", "app"])
        self.assertEqual(labels_fb, ["taskset -c 0-3"])

    def test_resolve_single_icd(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            icd_dir = Path(tmp)
            lvp = icd_dir / "lvp_icd.x86_64.json"
            hw = icd_dir / "radeon_icd.json"
            hw32 = icd_dir / "intel_icd.i686.json"
            for path in (lvp, hw, hw32):
                path.write_text("{}", encoding="utf-8")

            self.assertEqual(
                ctp.resolve_single_icd("auto", (icd_dir,), env={}), hw.resolve()
            )
            self.assertEqual(
                ctp.resolve_single_icd(
                    "auto", (icd_dir,), env={"VK_DRIVER_FILES": str(lvp)}
                ),
                lvp.resolve(),
            )
            self.assertEqual(
                ctp.resolve_single_icd(str(lvp), (icd_dir,), env={}), lvp.resolve()
            )
            self.assertEqual(
                ctp.resolve_single_icd("radeon", (icd_dir,), env={}), hw.resolve()
            )
            with self.assertRaisesRegex(ValueError, "Vulkan ICD not found"):
                ctp.resolve_single_icd("missing", (icd_dir,), env={})

    def test_container_wrap_and_missing_runtime(self) -> None:
        with mock.patch.object(
            ctp, "detect_container_runtime", return_value="/usr/bin/podman"
        ):
            wrapped, labels = ctp.wrap_command(
                ["/app/openbof"],
                cpu_quota="150%",
                memory_max="384M",
                cores=2,
                container_image="ubuntu:24.04",
                use_stdin=True,
                env_overrides={"VK_DRIVER_FILES": "/etc/vulkan/icd.d/radeon_icd.json"},
                mounts=[(Path("/app"), "ro"), (Path("/app"), "rw")],
                workdir=Path("/app"),
            )
        self.assertEqual(
            wrapped[:5], ["/usr/bin/podman", "run", "--rm", "--network=none", "-i"]
        )
        self.assertEqual(wrapped[wrapped.index("--cpus") + 1], "1.5")
        self.assertEqual(wrapped[wrapped.index("--memory") + 1], "384M")
        self.assertEqual(wrapped[wrapped.index("--memory-swap") + 1], "384M")
        self.assertEqual(wrapped.count("-v"), 1)
        self.assertIn("VK_DRIVER_FILES=/etc/vulkan/icd.d/radeon_icd.json", wrapped)
        self.assertEqual(labels, ["podman(image=ubuntu:24.04,cpus=1.5,memory=384M)"])

        with (
            mock.patch.object(ctp, "detect_container_runtime", return_value=None),
            self.assertRaisesRegex(RuntimeError, "Container runtime not found"),
        ):
            ctp.wrap_command(["app"], container_image="ubuntu:24.04")

    def test_main_propagates_single_icd_env(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            icd = Path(tmp) / "radeon_icd.json"
            icd.write_text("{}", encoding="utf-8")
            seen_env: dict[str, str] = {}

            def fake_run(_cmd, _stdin, _taskset, *, env=None, already_wrapped=False):
                assert env is not None
                assert already_wrapped
                seen_env.update(env)
                return 0, 1024

            with mock.patch.object(ctp, "run_with_peak_rss", side_effect=fake_run):
                rc = ctp.main(
                    [
                        "--profile",
                        "low-end",
                        "--no-systemd",
                        "--no-affinity",
                        "--single-icd",
                        str(icd),
                        "--",
                        "true",
                    ]
                )
        self.assertEqual(rc, 0)
        self.assertEqual(seen_env["VK_DRIVER_FILES"], str(icd.resolve()))
        self.assertEqual(seen_env["VK_ICD_FILENAMES"], str(icd.resolve()))

    def test_parse_ver_and_audit_glibc(self) -> None:
        self.assertGreater(ctp.parse_ver("2.41"), ctp.parse_ver("2.39"))
        with tempfile.TemporaryDirectory() as tmp:
            elf = Path(tmp) / "sample.so"
            elf.write_bytes(b"\x7fELF" + b"\x00" * 16)
            ver_out = "Version needs:\n  GLIBC_2.34\n  GLIBC_2.41\n"
            with (
                mock.patch.object(ctp.shutil, "which", return_value="/usr/bin/readelf"),
                mock.patch.object(ctp.subprocess, "check_output", return_value=ver_out),
            ):
                hi, bad = ctp.audit_glibc([Path(tmp)], "2.41")
        self.assertEqual(hi, "2.41")
        self.assertEqual(bad, [])


if __name__ == "__main__":
    unittest.main()
