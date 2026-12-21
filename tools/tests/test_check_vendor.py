#!/usr/bin/env python3
"""Offline verifier tests for tools/check_vendor.py."""

from __future__ import annotations

import contextlib
import hashlib
import io
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_vendor as vendor

NOTICE = "docs/notices/tiny.txt"


def _sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _write(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def _manifest(root: Path, body: str) -> Path:
    path = root / "third_party/vendor.toml"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(body, encoding="utf-8")
    return path


def _entry(
    *,
    path: str = "third_party/tiny",
    sha256: str | None = None,
    tree_sha256: str | None = None,
    archive_sha256: str | None = None,
    notice: str = NOTICE,
    license_name: str = "MIT",
) -> str:
    lines = [
        "[tiny]",
        'version = "1.0"',
        f'license = "{license_name}"',
        f'notice = "{notice}"',
        f'path = "{path}"',
    ]
    if sha256 is not None:
        lines.append(f'sha256 = "{sha256}"')
    if tree_sha256 is not None:
        lines.append(f'tree_sha256 = "{tree_sha256}"')
    if archive_sha256 is not None:
        lines.append(f'archive_sha256 = "{archive_sha256}"')
    return "\n".join(lines) + "\n"


class TreeHashTest(unittest.TestCase):
    def test_tree_hash_matches_exact_pipeline_semantics(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            _write(root / "a.txt", b"alpha")
            _write(root / "sub/b.bin", b"beta")
            tracked = ["a.txt", "sub/b.bin"]
            expected_stream = (
                f"{_sha(b'alpha')}  a.txt\n{_sha(b'beta')}  sub/b.bin\n"
            ).encode()
            self.assertEqual(
                vendor.tree_sha256(root, tracked),
                hashlib.sha256(expected_stream).hexdigest(),
            )

    def test_sha256sum_line_escapes_special_names(self) -> None:
        digest = "0" * 64
        self.assertEqual(
            vendor.sha256sum_line(digest, "a b.txt"), f"{digest}  a b.txt\n"
        )
        self.assertEqual(
            vendor.sha256sum_line(digest, "c\nd.txt"), f"\\{digest}  c\\nd.txt\n"
        )
        self.assertEqual(
            vendor.sha256sum_line(digest, "e\\f.txt"), f"\\{digest}  e\\\\f.txt\n"
        )
        self.assertEqual(
            vendor.sha256sum_line(digest, "cr\r.txt"), f"\\{digest}  cr\\r.txt\n"
        )

    def test_tree_hash_rejects_empty_or_missing_files(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            with self.assertRaisesRegex(vendor.VendorError, "no tracked files"):
                vendor.tree_sha256(root, [])
            with self.assertRaisesRegex(vendor.VendorError, "missing"):
                vendor.tree_sha256(root, ["missing.h"])


class VerifyTest(unittest.TestCase):
    def _layout(self, root: Path) -> None:
        _write(root / NOTICE, b"MIT notice\n")
        _write(root / "third_party/tiny/a.txt", b"alpha")
        _write(root / "third_party/tiny/b.txt", b"beta")

    def _tree(self, root: Path) -> str:
        return vendor.tree_sha256(root / "third_party/tiny", ["a.txt", "b.txt"])

    def test_tree_hash_pass_reports_archive_as_unverified(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            self._layout(root)
            tree = self._tree(root)
            archive = "a" * 64
            manifest = _manifest(
                root,
                _entry(tree_sha256=tree, archive_sha256=archive),
            )
            with mock.patch.object(
                vendor, "git_tracked_files", return_value=["a.txt", "b.txt"]
            ):
                report = vendor.verify_vendor(root, manifest)
            self.assertFalse(report.failed)
            self.assertEqual(len(report.entries), 1)
            text = vendor.format_report(report)
            self.assertIn("LOCAL       tiny: tree_sha256", text)
            self.assertIn(f"UNVERIFIED  tiny: archive_sha256 {archive}", text)
            self.assertIn("notice docs/notices/tiny.txt", text)

    def test_local_member_and_supplied_archives_must_both_match(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            self._layout(root)
            digest = _sha(b"archive")
            body = _entry(
                tree_sha256=self._tree(root),
                sha256=_sha(b"alpha"),
                archive_sha256=digest,
            )
            with mock.patch.object(
                vendor, "git_tracked_files", return_value=["a.txt", "b.txt"]
            ):
                for member in ("", 'file = "missing.txt"', 'file = "b.txt"'):
                    with self.subTest(member=member):
                        report = vendor.verify_vendor(
                            root, _manifest(root, body + member)
                        )
                        self.assertTrue(report.failed)
                manifest = _manifest(root, body + 'file = "a.txt"')
                self.assertTrue(vendor.verify_vendor(root, manifest, root).failed)
                _write(root / "tiny.tar.gz", b"wrong")
                self.assertTrue(vendor.verify_vendor(root, manifest, root).failed)
                _write(root / "tiny.tar.gz", b"archive")
                report = vendor.verify_vendor(root, manifest, root)
                self.assertFalse(report.failed, vendor.format_report(report))
                self.assertFalse(report.entries[0].unverified)

    def test_tree_hash_mismatch_fails_with_reproduction_command(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            self._layout(root)
            expected = "0" * 64
            actual = self._tree(root)
            manifest = _manifest(root, _entry(tree_sha256=expected))
            with mock.patch.object(
                vendor, "git_tracked_files", return_value=["a.txt", "b.txt"]
            ):
                report = vendor.verify_vendor(root, manifest)
            self.assertTrue(report.failed)
            error = report.entries[0].errors[0]
            self.assertIn("tree_sha256 mismatch", error)
            self.assertIn(expected, error)
            self.assertIn(actual, error)
            self.assertIn("git ls-files -z | xargs -0 sha256sum | sha256sum", error)

    def test_single_file_hash_pass_and_mismatch(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            self._layout(root)
            (root / "third_party/tiny/b.txt").unlink()
            digest = _sha(b"alpha")
            good = _manifest(root, _entry(sha256=digest))
            with mock.patch.object(vendor, "git_tracked_files", return_value=["a.txt"]):
                report = vendor.verify_vendor(root, good)
            self.assertFalse(report.failed)
            self.assertIn(
                f"LOCAL       tiny: sha256 {digest} (third_party/tiny/a.txt)",
                vendor.format_report(report),
            )

            bad = _manifest(root, _entry(sha256="c" * 64))
            with mock.patch.object(vendor, "git_tracked_files", return_value=["a.txt"]):
                report = vendor.verify_vendor(root, bad)
            self.assertTrue(report.failed)
            error = report.entries[0].errors[0]
            self.assertIn("sha256 mismatch", error)
            self.assertIn("third_party/tiny/a.txt", error)

    def test_single_file_path_entry_does_not_use_git(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            _write(root / NOTICE, b"notice\n")
            _write(root / "third_party/tiny/tiny.h", b"header\n")
            digest = _sha(b"header\n")
            manifest = _manifest(
                root, _entry(path="third_party/tiny/tiny.h", sha256=digest)
            )
            with mock.patch.object(vendor, "git_tracked_files") as tracked:
                report = vendor.verify_vendor(root, manifest)
            self.assertFalse(report.failed)
            tracked.assert_not_called()

    def test_multi_file_vendor_requires_tree_hash(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            self._layout(root)
            manifest = _manifest(root, _entry(sha256="d" * 64))
            with mock.patch.object(
                vendor, "git_tracked_files", return_value=["a.txt", "b.txt"]
            ):
                report = vendor.verify_vendor(root, manifest)
            self.assertTrue(report.failed)
            self.assertIn("requires tree_sha256", report.entries[0].errors[0])

    def test_no_tracked_files_and_missing_tracked_file_fail(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            self._layout(root)
            manifest = _manifest(root, _entry(tree_sha256="e" * 64))
            with mock.patch.object(vendor, "git_tracked_files", return_value=[]):
                report = vendor.verify_vendor(root, manifest)
            self.assertTrue(report.failed)
            self.assertIn("no git-tracked files", report.entries[0].errors[0])

            with mock.patch.object(
                vendor,
                "git_tracked_files",
                return_value=["a.txt", "missing.txt"],
            ):
                report = vendor.verify_vendor(root, manifest)
            self.assertTrue(report.failed)
            self.assertIn("missing or not a regular file", report.entries[0].errors[0])

    def test_notice_license_and_path_checks_fail_closed(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            self._layout(root)
            digest = _sha(b"alpha")
            cases = [
                (_entry(notice="docs/notices/missing.txt", sha256=digest), "missing"),
                (_entry(notice="../escape.txt", sha256=digest), "escapes root"),
                (_entry(path="../escape", sha256=digest), "escapes root"),
                (_entry(license_name="", sha256=digest), "license"),
                (_entry(sha256="not-a-hash"), "64 lowercase hex"),
            ]
            with mock.patch.object(vendor, "git_tracked_files", return_value=["a.txt"]):
                for body, expected in cases:
                    with self.subTest(expected=expected):
                        report = vendor.verify_vendor(root, _manifest(root, body))
                        self.assertTrue(report.failed)
                        self.assertIn(expected, report.entries[0].errors[0])

            _write(root / NOTICE, b" \n\t")
            report = vendor.verify_vendor(root, _manifest(root, _entry(sha256=digest)))
            self.assertTrue(report.failed)
            self.assertIn("notice file is empty", report.entries[0].errors[0])

    def test_invalid_manifest_fails_closed(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            report = vendor.verify_vendor(root, root / "missing.toml")
            self.assertTrue(report.failed)
            self.assertIn("cannot read manifest", report.errors[0])

            bad = _manifest(root, "[tiny\n")
            report = vendor.verify_vendor(root, bad)
            self.assertTrue(report.failed)
            self.assertIn("invalid manifest", report.errors[0])

            empty = _manifest(root, "# no entries\n")
            report = vendor.verify_vendor(root, empty)
            self.assertTrue(report.failed)
            self.assertIn("no vendor entries", report.errors[0])

            scalar = _manifest(root, 'tiny = "not a table"\n')
            report = vendor.verify_vendor(root, scalar)
            self.assertTrue(report.failed)
            self.assertIn("must be a TOML table", report.errors[0])

    def test_archive_only_entry_fails_without_local_hash(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            self._layout(root)
            (root / "third_party/tiny/b.txt").unlink()
            manifest = _manifest(root, _entry(archive_sha256="f" * 64))
            with mock.patch.object(vendor, "git_tracked_files", return_value=["a.txt"]):
                report = vendor.verify_vendor(root, manifest)
            self.assertTrue(report.failed)
            self.assertIn("no local hash", report.entries[0].errors[0])


class GitAndCliTest(unittest.TestCase):
    def test_git_tracked_files_parses_nul_output_and_failure(self) -> None:
        root = Path("root")
        with mock.patch.object(vendor.subprocess, "run") as run:
            run.return_value = subprocess.CompletedProcess(
                "git", 0, stdout=b"a.txt\0sub/b.txt\0"
            )
            self.assertEqual(vendor.git_tracked_files(root), ["a.txt", "sub/b.txt"])
            run.return_value = subprocess.CompletedProcess("git", 7, stderr=b"boom")
            with self.assertRaisesRegex(
                vendor.VendorError, "git ls-files failed.*boom"
            ):
                vendor.git_tracked_files(root)

    def test_main_exit_codes_and_default_manifest(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            _write(root / NOTICE, b"notice\n")
            _write(root / "third_party/tiny/a.txt", b"alpha")
            digest = _sha(b"alpha")
            _manifest(root, _entry(sha256=digest))
            out = io.StringIO()
            with (
                mock.patch.object(vendor, "git_tracked_files", return_value=["a.txt"]),
                contextlib.redirect_stdout(out),
            ):
                self.assertEqual(vendor.main(["--root", str(root)]), 0)
            self.assertIn("LOCAL       tiny: sha256", out.getvalue())

            _manifest(root, _entry(sha256="0" * 64))
            err = io.StringIO()
            with (
                mock.patch.object(vendor, "git_tracked_files", return_value=["a.txt"]),
                contextlib.redirect_stderr(err),
            ):
                self.assertEqual(vendor.main(["--root", str(root)]), 1)
            self.assertIn("FAIL        tiny:", err.getvalue())


if __name__ == "__main__":
    unittest.main()
