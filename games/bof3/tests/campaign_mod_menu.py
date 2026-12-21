"""Real-disc interactive E2E test for the F10 Mods overlay and F6 campaign reload."""

from __future__ import annotations

import argparse
import hashlib
import os
import select
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Self

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from disc_source import resolve_disc
from parity.png import decode_png_rgba
from parity.runners import headless_env

TESTS = Path(__file__).resolve().parent
FIXTURE_PACK = TESTS / "fixtures/campaign_control"
REAL_PACK = TESTS.parent / "packs/quick_menus"
MOD_ID = "test.campaign_control"
VIEWPORT = (320, 240)
# The pinned retail intro reveals the title screen at this tick.
BOOT_TICKS = 883
BROKEN_CONTROL = '--!strict\nerror("campaign-control-failed")\n'
PROFILE_MAGIC = b"MODS"
PROFILE_VERSION = 1
SAVE_SECTION = 1
SETTINGS_SECTION = 2


def _append_string(out: bytearray, text: str) -> None:
    encoded = text.encode("utf-8")
    out += struct.pack("<Q", len(encoded))
    out += encoded


def _append_blob(out: bytearray, blob: bytes) -> None:
    out += struct.pack("<Q", len(blob))
    out += blob


def encode_profile(
    saves: dict[str, bytes], settings: dict[tuple[str, str], int]
) -> bytes:
    out = bytearray()
    out += PROFILE_MAGIC + struct.pack("<III", PROFILE_VERSION, 2, 0)
    payload = bytearray(struct.pack("<Q", len(saves)))
    for mod_id, blob in sorted(saves.items()):
        _append_string(payload, mod_id)
        _append_blob(payload, blob)
    out += struct.pack("<IQ", SAVE_SECTION, len(payload)) + payload
    ordered = sorted(settings.items())
    payload = bytearray(struct.pack("<Q", len(ordered)))
    for (mod_id, option_id), value in ordered:
        _append_string(payload, mod_id)
        _append_string(payload, option_id)
        payload += struct.pack("<i", value)
    out += struct.pack("<IQ", SETTINGS_SECTION, len(payload)) + payload
    return bytes(out)


class _ProfileReader:
    def __init__(self, data: bytes) -> None:
        self._data = data
        self._position = 0

    def take(self, size: int) -> bytes:
        end = self._position + size
        if size < 0 or end > len(self._data):
            raise ValueError("truncated mod profile")
        chunk = self._data[self._position : end]
        self._position = end
        return chunk

    def unpack(self, fmt: str) -> tuple[int, ...]:
        return struct.unpack(fmt, self.take(struct.calcsize(fmt)))

    def text(self) -> str:
        return self.take(self.unpack("<Q")[0]).decode("utf-8")

    def remaining(self) -> int:
        return len(self._data) - self._position


def decode_profile(data: bytes) -> tuple[dict[str, bytes], dict[tuple[str, str], int]]:
    reader = _ProfileReader(data)
    if reader.take(4) != PROFILE_MAGIC:
        raise ValueError("bad mod profile magic")
    version, sections, reserved = reader.unpack("<III")
    if version != PROFILE_VERSION or sections != 2 or reserved != 0:
        raise ValueError("bad mod profile header")
    saves: dict[str, bytes] = {}
    settings: dict[tuple[str, str], int] = {}
    seen: set[int] = set()
    for _ in range(sections):
        tag, length = reader.unpack("<IQ")
        section = _ProfileReader(reader.take(length))
        if tag in seen or tag not in (SAVE_SECTION, SETTINGS_SECTION):
            raise ValueError("bad mod profile section")
        seen.add(tag)
        count = section.unpack("<Q")[0]
        for _ in range(count):
            if tag == SAVE_SECTION:
                mod_id = section.text()
                if mod_id in saves:
                    raise ValueError("duplicate mod save")
                saves[mod_id] = section.take(section.unpack("<Q")[0])
            else:
                mod_id, option_id = section.text(), section.text()
                key = (mod_id, option_id)
                if key in settings:
                    raise ValueError("duplicate mod setting")
                settings[key] = section.unpack("<i")[0]
        if section.remaining() != 0:
            raise ValueError("trailing mod profile section bytes")
    if seen != {SAVE_SECTION, SETTINGS_SECTION} or reader.remaining() != 0:
        raise ValueError("incomplete mod profile")
    return saves, settings


def read_profile(
    path: Path,
) -> tuple[bytes, dict[str, bytes], dict[tuple[str, str], int]]:
    raw = path.read_bytes()
    saves, settings = decode_profile(raw)
    if encode_profile(saves, settings) != raw:
        raise AssertionError(f"mod profile is not canonically encoded: {path}")
    return raw, saves, settings


def digest_png(path: Path) -> bytes:
    width, height, rgba = decode_png_rgba(path)
    if (width, height) != VIEWPORT:
        raise AssertionError(f"unexpected capture size {(width, height)} for {path}")
    non_black = sum(
        r > 8 or g > 8 or b > 8
        for r, g, b in zip(rgba[::4], rgba[1::4], rgba[2::4], strict=True)
    )
    if non_black <= 500:
        raise AssertionError(f"capture appears blank: {path} ({non_black} lit pixels)")
    return hashlib.sha256(rgba).digest()


def assert_title_frame(frame: dict[str, str]) -> None:
    if frame["mode"] != "Session":
        raise AssertionError(frame)
    if frame["playing_movie"] != "0":
        raise AssertionError(frame)
    if frame["area"].startswith("area"):
        raise AssertionError(frame)


class HostSession:
    def __init__(
        self,
        executable: Path,
        disc: str,
        profile: Path,
        packs: tuple[Path, ...],
        scratch: Path,
    ) -> None:
        scratch.mkdir(parents=True, exist_ok=True)
        env = headless_env()
        for name in (
            "home",
            "xdg-config",
            "xdg-cache",
            "xdg-data",
            "xdg-state",
            "tmp",
        ):
            (scratch / name).mkdir(exist_ok=True)
        env["HOME"] = str(scratch / "home")
        env["XDG_CONFIG_HOME"] = str(scratch / "xdg-config")
        env["XDG_CACHE_HOME"] = str(scratch / "xdg-cache")
        env["XDG_DATA_HOME"] = str(scratch / "xdg-data")
        env["XDG_STATE_HOME"] = str(scratch / "xdg-state")
        env["TMPDIR"] = str(scratch / "tmp")
        args = [
            str(executable),
            "--offscreen",
            "--capture-only",
            "--mute-audio",
            "--movie",
            "none",
            "--size",
            f"{VIEWPORT[0]}x{VIEWPORT[1]}",
            "--profile",
            str(profile),
            "--disc",
            disc,
        ]
        for pack in packs:
            args.extend(["--mod", str(pack)])
        self._log_path = scratch / "stderr.log"
        self._log = self._log_path.open("wb")
        self._proc = subprocess.Popen(
            args,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=self._log,
            env=env,
        )
        self._buffer = bytearray()

    def __enter__(self) -> Self:
        return self

    def __exit__(self, exc_type, exc, traceback) -> bool:
        if exc_type is not None:
            self._abort()
            return False
        self._finish()
        return False

    def _tail(self) -> str:
        try:
            self._log.flush()
        except ValueError:
            pass
        try:
            return self._log_path.read_text(encoding="utf-8", errors="replace")[-2000:]
        except OSError:
            return ""

    def _abort(self) -> None:
        if self._proc.poll() is None:
            self._proc.terminate()
            try:
                self._proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self._proc.kill()
                self._proc.wait()
        for stream in (self._proc.stdin, self._proc.stdout, self._log):
            if stream is not None:
                try:
                    stream.close()
                except OSError:
                    pass

    def _finish(self) -> None:
        assert self._proc.stdin is not None and self._proc.stdout is not None
        self._proc.stdin.close()
        try:
            returncode = self._proc.wait(timeout=60)
        except subprocess.TimeoutExpired:
            self._proc.kill()
            self._proc.wait()
            raise AssertionError(f"client timed out:\n{self._tail()}") from None
        tail = self._tail()
        self._log.close()
        self._proc.stdout.close()
        if returncode != 0:
            raise AssertionError((returncode, tail))

    def _read_frame(self) -> dict[str, str]:
        assert self._proc.stdout is not None
        descriptor = self._proc.stdout.fileno()
        deadline = time.monotonic() + 60.0
        while True:
            newline = self._buffer.find(b"\n")
            if newline >= 0:
                line = bytes(self._buffer[:newline]).decode("utf-8")
                del self._buffer[: newline + 1]
                if not line.startswith("FRAME "):
                    continue
                return {
                    key: value
                    for token in line.split()[1:]
                    if "=" in token
                    for key, value in (token.split("=", 1),)
                }
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise AssertionError(f"timed out waiting for FRAME:\n{self._tail()}")
            ready, _, _ = select.select([descriptor], [], [], remaining)
            if not ready:
                continue
            chunk = os.read(descriptor, 65536)
            if not chunk:
                self._proc.wait()
                raise AssertionError(
                    f"client exited early ({self._proc.returncode}):\n{self._tail()}"
                )
            self._buffer.extend(chunk)

    def send(
        self, key: str, frames: int = 1, capture: Path | None = None
    ) -> dict[str, str]:
        assert self._proc.stdin is not None
        parts = [key, str(frames)]
        if capture is not None:
            capture.parent.mkdir(parents=True, exist_ok=True)
            parts.append(str(capture))
        line = " ".join(parts) + "\n"
        self._proc.stdin.write(line.encode("utf-8"))
        self._proc.stdin.flush()
        frame = self._read_frame()
        if "stubs" in frame and frame["stubs"] != "0":
            raise AssertionError(frame)
        return frame


def install_pack(destination: Path) -> Path:
    destination.mkdir(parents=True, exist_ok=True)
    target = destination / "campaign_control"
    shutil.copytree(FIXTURE_PACK, target)
    return target


def publish(source: Path, output: Path, name: str) -> None:
    shutil.copyfile(source, output / name)


def check_menu_edits_and_persistence(
    executable: Path, disc: str, run_dir: Path, output: Path
) -> None:
    pack = install_pack(run_dir)
    profile_dir = run_dir / "profile"
    profile_file = profile_dir / "mods.bin"
    shots = run_dir / "shots"
    scratch = run_dir / "first-session"
    with HostSession(
        executable, disc, profile_dir, (REAL_PACK, pack), scratch
    ) as session:
        title = session.send("none", BOOT_TICKS, capture=shots / "title.png")
        assert_title_frame(title)
        tick = int(title["ticks"])
        if tick < 1 or title["banner"] != "" or title["reloads"] != "0":
            raise AssertionError(title)
        if profile_file.exists():
            raise AssertionError("fresh profile already has mod settings")
        title_digest = digest_png(shots / "title.png")

        opened = session.send("mods", capture=shots / "menu.png")
        if int(opened["ticks"]) != tick or opened["banner"] != "":
            raise AssertionError(opened)
        menu_digest = digest_png(shots / "menu.png")
        if menu_digest == title_digest:
            raise AssertionError("F10 did not draw the Mods overlay")

        browse_left = session.send("left", capture=shots / "browse-left.png")
        browse_right = session.send("right", capture=shots / "browse-right.png")
        if int(browse_left["ticks"]) != tick or int(browse_right["ticks"]) != tick:
            raise AssertionError("browse input advanced the game")
        if digest_png(shots / "browse-left.png") != digest_png(
            shots / "browse-right.png"
        ):
            raise AssertionError("Left/Right changed a browse row")
        if profile_file.exists():
            raise AssertionError("browsing created a profile")

        power = session.send("down", capture=shots / "power.png")
        if digest_png(shots / "power.png") == menu_digest:
            raise AssertionError("Down did not move the selection")
        if int(power["ticks"]) != tick or profile_file.exists():
            raise AssertionError(power)

        session.send("confirm", capture=shots / "edit.png")
        draft = session.send("right", capture=shots / "draft.png")
        if digest_png(shots / "draft.png") == digest_png(shots / "edit.png"):
            raise AssertionError("Right did not change the draft value")
        if int(draft["ticks"]) != tick:
            raise AssertionError(draft)
        cancelled = session.send("cancel", capture=shots / "cancelled.png")
        if digest_png(shots / "cancelled.png") != digest_png(shots / "power.png"):
            raise AssertionError("Cancel did not discard the draft")
        if int(cancelled["ticks"]) != tick or profile_file.exists():
            raise AssertionError(cancelled)

        session.send("confirm")
        session.send("right")
        committed = session.send("confirm")
        if int(committed["ticks"]) != tick:
            raise AssertionError(committed)
        first_bytes, saves, settings = read_profile(profile_file)
        expected_edit = {(MOD_ID, "enabled"): 1, (MOD_ID, "power"): 3}
        if saves != {} or settings != expected_edit:
            raise AssertionError((saves, settings))

        before_action = session.send("down", capture=shots / "before-action.png")
        action = session.send("confirm", capture=shots / "action.png")
        if int(before_action["ticks"]) != tick or int(action["ticks"]) != tick:
            raise AssertionError("action advanced the game")
        if digest_png(shots / "action.png") == digest_png(shots / "before-action.png"):
            raise AssertionError("action status did not change the drawer")
        if profile_file.read_bytes() != first_bytes:
            raise AssertionError("unchanged action rewrote the profile")

        session.send("up")
        session.send("up")
        session.send("confirm")
        session.send("left")
        session.send("confirm")
        _, _, toggled_off = read_profile(profile_file)
        if toggled_off != {(MOD_ID, "enabled"): 0, (MOD_ID, "power"): 3}:
            raise AssertionError(toggled_off)
        hidden = session.send("none", capture=shots / "hidden.png")
        if int(hidden["ticks"]) != tick:
            raise AssertionError(hidden)
        hidden_bytes = profile_file.read_bytes()
        # Power is hidden: Down lands on Report, so edit keys cannot lower Power.
        session.send("down")
        session.send("confirm")
        session.send("left")
        session.send("confirm")
        if profile_file.read_bytes() != hidden_bytes:
            raise AssertionError("hidden Power row could still be committed")
        session.send("up")
        session.send("confirm")
        session.send("right")
        session.send("confirm")
        toggled_on_bytes, saves, toggled_on = read_profile(profile_file)
        if saves != {} or toggled_on != expected_edit:
            raise AssertionError((saves, toggled_on))

        closed = session.send("cancel")
        if int(closed["ticks"]) != tick:
            raise AssertionError(closed)
        if profile_file.read_bytes() != toggled_on_bytes:
            raise AssertionError("closing menu rewrote the profile")
        final = session.send("none", capture=shots / "closed.png")
        if int(final["ticks"]) != tick + 1:
            raise AssertionError(final)
        assert_title_frame(final)
        if digest_png(shots / "closed.png") == digest_png(shots / "hidden.png"):
            raise AssertionError("menu did not close")

    _, saves, settings = read_profile(profile_file)
    if saves.get(MOD_ID) != b"8:reported7:false:3\n":
        raise AssertionError(f"mod save missing after client restart: {saves!r}")
    foreign_blob = bytes([0x00, 0x4D, 0x4F, 0x44, 0x53, 0xFF, 0x7A])
    saves["test.foreign"] = foreign_blob
    settings[("test.foreign", "keep")] = 42
    seeded = encode_profile(saves, settings)
    profile_file.write_bytes(seeded)
    seeded_digest = hashlib.sha256(seeded).hexdigest()

    with (pack / "scripts/control.luau").open("a", encoding="utf-8") as control:
        control.write('\nassert(saves.get("reported") == "false:3")\n')
    second_shots = run_dir / "second-shots"
    with HostSession(
        executable,
        disc,
        profile_dir,
        (REAL_PACK, pack),
        run_dir / "second-session",
    ) as session:
        title = session.send("none", BOOT_TICKS, capture=second_shots / "title.png")
        assert_title_frame(title)
        tick = int(title["ticks"])
        session.send("mods", capture=second_shots / "menu.png")
        session.send("down")
        session.send("menu")  # Campaign Enter is bound to Start.
        session.send("left")
        committed = session.send("confirm")
        if int(committed["ticks"]) != tick:
            raise AssertionError(committed)
        updated_bytes, saves, settings = read_profile(profile_file)
        expected_restore = {
            (MOD_ID, "enabled"): 1,
            (MOD_ID, "power"): 2,
            ("test.foreign", "keep"): 42,
        }
        expected_saves = {
            MOD_ID: b"8:reported7:false:3\n",
            "test.foreign": foreign_blob,
        }
        if saves != expected_saves or settings != expected_restore:
            raise AssertionError((saves, settings))
        if hashlib.sha256(updated_bytes).hexdigest() == seeded_digest:
            raise AssertionError("saved profile bytes did not change")

        before_noop = profile_file.read_bytes()
        session.send("confirm")
        session.send("confirm")
        if profile_file.read_bytes() != before_noop:
            raise AssertionError("unchanged commit rewrote the profile")

        toggled = session.send("mods")
        if int(toggled["ticks"]) != tick:
            raise AssertionError(toggled)
        final = session.send("none", capture=second_shots / "closed.png")
        if int(final["ticks"]) != tick + 1:
            raise AssertionError(final)
        assert_title_frame(final)

    publish(shots / "menu.png", output, "edit-menu.png")
    publish(shots / "action.png", output, "edit-action-status.png")
    publish(shots / "hidden.png", output, "edit-hidden-power.png")


def check_failed_reload_recovery(
    executable: Path, disc: str, run_dir: Path, output: Path
) -> None:
    pack = install_pack(run_dir)
    script = pack / "scripts/control.luau"
    good_script = script.read_bytes()
    profile_dir = run_dir / "profile"
    profile_file = profile_dir / "mods.bin"
    shots = run_dir / "shots"
    with HostSession(
        executable, disc, profile_dir, (REAL_PACK, pack), run_dir / "session"
    ) as session:
        title = session.send("none", BOOT_TICKS, capture=shots / "title.png")
        assert_title_frame(title)
        tick = int(title["ticks"])
        session.send("mods", capture=shots / "menu.png")
        session.send("down")
        session.send("confirm")
        session.send("right")
        session.send("confirm")
        session.send("up")
        session.send("confirm")
        session.send("left")
        session.send("confirm")
        _, saves, settings = read_profile(profile_file)
        if saves != {} or settings != {(MOD_ID, "enabled"): 0, (MOD_ID, "power"): 3}:
            raise AssertionError((saves, settings))
        closed = session.send("cancel")
        if int(closed["ticks"]) != tick:
            raise AssertionError(closed)

        script.write_text(BROKEN_CONTROL, encoding="utf-8")
        failed = session.send("reload")
        if int(failed["ticks"]) != tick + 1 or failed["reloads"] != "0":
            raise AssertionError(failed)
        if not failed["banner"].startswith("Campaign_mod:"):
            raise AssertionError(failed)
        if "campaign-control-failed" not in failed["banner"]:
            raise AssertionError(failed)

        session.send("mods", capture=shots / "after-failure.png")
        session.send("confirm")
        session.send("right")
        session.send("confirm")
        _, _, survived = read_profile(profile_file)
        if survived != {(MOD_ID, "enabled"): 1, (MOD_ID, "power"): 3}:
            raise AssertionError(survived)
        session.send("cancel")

        script.write_bytes(good_script)
        reloaded = session.send("reload")
        if int(reloaded["ticks"]) != tick + 2 or reloaded["reloads"] != "1":
            raise AssertionError(reloaded)
        if reloaded["banner"] != "":
            raise AssertionError(reloaded)

        session.send("mods", capture=shots / "recovered.png")
        session.send("down")
        session.send("confirm")
        session.send("left")
        session.send("confirm")
        _, saves, settings = read_profile(profile_file)
        if saves != {} or settings != {(MOD_ID, "enabled"): 1, (MOD_ID, "power"): 2}:
            raise AssertionError((saves, settings))
        session.send("cancel")
        final = session.send("none", capture=shots / "closed.png")
        if int(final["ticks"]) != tick + 3:
            raise AssertionError(final)
        assert_title_frame(final)

    publish(shots / "recovered.png", output, "failed-f6-recovered.png")


def check_corrupt_profile_untouched(executable: Path, disc: str, run_dir: Path) -> None:
    pack = install_pack(run_dir)
    profile_dir = run_dir / "profile"
    profile_dir.mkdir(parents=True)
    profile_file = profile_dir / "mods.bin"
    corrupt = b"MODS\xff\xff\xff\xffcorrupt profile"
    profile_file.write_bytes(corrupt)
    corrupt_digest = hashlib.sha256(corrupt).hexdigest()
    shots = run_dir / "shots"
    with HostSession(
        executable, disc, profile_dir, (REAL_PACK, pack), run_dir / "session"
    ) as session:
        title = session.send("none", BOOT_TICKS, capture=shots / "title.png")
        assert_title_frame(title)
        tick = int(title["ticks"])
        session.send("mods", capture=shots / "menu.png")
        if digest_png(shots / "menu.png") == digest_png(shots / "title.png"):
            raise AssertionError("corrupt profile still draws the Mods overlay")
        session.send("down")
        session.send("confirm")
        session.send("right")
        session.send("confirm")
        if profile_file.read_bytes() != corrupt:
            raise AssertionError("corrupt profile was overwritten")
        if hashlib.sha256(profile_file.read_bytes()).hexdigest() != corrupt_digest:
            raise AssertionError("corrupt profile digest changed")
        cancelled = session.send("cancel")
        if int(cancelled["ticks"]) != tick:
            raise AssertionError(cancelled)
        final = session.send("none")
        if int(final["ticks"]) != tick + 1:
            raise AssertionError(final)
        assert_title_frame(final)


def main(executable: Path, output: Path) -> int:
    if not __debug__:
        raise RuntimeError("This test requires Python assertions")
    disc = resolve_disc(os.getenv("BOF3_DISC", ""))
    if not disc:
        print("Set BOF3_DISC to exercise the F10 Mods overlay E2E test.")
        return 77
    if not REAL_PACK.is_dir() or not (FIXTURE_PACK / "pack.toml").is_file():
        raise AssertionError("missing campaign mod test packs")
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output, prefix="campaign_mod_menu_") as temp:
        run_dir = Path(temp)
        check_menu_edits_and_persistence(executable, disc, run_dir / "edits", output)
        check_failed_reload_recovery(executable, disc, run_dir / "reload", output)
        check_corrupt_profile_untouched(executable, disc, run_dir / "corrupt")
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path)
    parsed = parser.parse_args()
    raise SystemExit(main(parsed.executable.resolve(), parsed.output.resolve()))
