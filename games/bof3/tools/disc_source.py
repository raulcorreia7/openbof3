"""Resolve a disc path or extract ISO-9660 files from a USA CUE, CHD, or data track."""

from __future__ import annotations

import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

RAW_SECTOR_SIZE = 2352
USER_SECTOR_SIZE = 2048
MODE2_USER_OFFSET = 24
PVD_SECTOR = 16


def resolve_disc(value: str) -> str:
    """Accept an exact path first, then a quoted home path with shell escapes."""
    if not value or "://" in value:
        return value
    source = Path(value)
    if not source.exists():
        if value.startswith("~/"):
            source = source.expanduser()
        if not source.exists():
            source = Path(re.sub(r"\\([ ()])", r"\1", str(source)))
    return str(source.resolve())


def cue_tracks(source: Path) -> tuple[Path, list[Path]]:
    if source.is_dir():
        cues = [
            p for p in source.iterdir() if p.suffix.lower() == ".cue" and p.is_file()
        ]
        if len(cues) != 1:
            raise ValueError(
                "select a single USA CUE file or a directory containing one"
            )
        source = cues[0]
    if source.suffix.lower() != ".cue":
        raise ValueError("track verification requires a CUE file")
    names = re.findall(
        r'^\s*FILE\s+"([^"]+)"\s+BINARY\s*$',
        source.read_text(),
        re.IGNORECASE | re.MULTILINE,
    )
    if not names:
        raise ValueError(f"missing CUE tracks in {source}")
    return source, [source.parent / name for name in names]


def unpack_chd(source: Path, folder: Path) -> Path:
    tool = shutil.which("chdman")
    if tool is None:
        raise ValueError("CHD extraction needs chdman from MAME tools on PATH")
    cue = folder / "disc.cue"
    subprocess.run(
        [
            tool,
            "extractcd",
            "--input",
            source.resolve(),
            "--output",
            cue.name,
            "--splitbin",
        ],
        cwd=folder,
        check=True,
    )
    return cue


def _detect_sector_layout(handle) -> tuple[int, int]:
    """Return (sector_stride, user_data_offset) for a 2352-byte BIN or 2048-byte ISO."""
    for stride, offset in (
        (RAW_SECTOR_SIZE, MODE2_USER_OFFSET),
        (USER_SECTOR_SIZE, 0),
    ):
        handle.seek(PVD_SECTOR * stride + offset)
        header = handle.read(6)
        if len(header) == 6 and header[0] == 1 and header[1:6] == b"CD001":
            return stride, offset
    raise ValueError(
        "unrecognized ISO-9660 sector layout (expected Mode 2 2352 or 2048)"
    )


def _read_user_sectors(
    handle, stride: int, offset: int, lba: int, byte_len: int
) -> bytes:
    out = bytearray()
    remaining = byte_len
    sector = lba
    while remaining > 0:
        handle.seek(sector * stride + offset)
        chunk = handle.read(min(USER_SECTOR_SIZE, remaining))
        if not chunk:
            raise ValueError(f"truncated disc image at sector {sector}")
        out.extend(chunk)
        remaining -= len(chunk)
        sector += 1
    return bytes(out)


def _read_raw_sectors(handle, stride: int, lba: int, sector_count: int) -> bytes:
    handle.seek(lba * stride)
    data = handle.read(sector_count * stride)
    if len(data) != sector_count * stride:
        raise ValueError(f"truncated disc stream at sector {lba}")
    return data


def _extract_dir(
    handle, stride: int, offset: int, lba: int, size: int, dest: Path
) -> int:
    dest.mkdir(parents=True, exist_ok=True)
    raw = _read_user_sectors(handle, stride, offset, lba, size)
    pos = 0
    count = 0
    while pos < len(raw):
        rec_len = raw[pos]
        if rec_len == 0:
            next_block = ((pos // USER_SECTOR_SIZE) + 1) * USER_SECTOR_SIZE
            pos = next_block
            continue
        if pos + rec_len > len(raw) or rec_len < 34:
            break
        child_lba = struct.unpack_from("<I", raw, pos + 2)[0]
        child_size = struct.unpack_from("<I", raw, pos + 10)[0]
        flags = raw[pos + 25]
        name_len = raw[pos + 32]
        name_bytes = raw[pos + 33 : pos + 33 + name_len]
        pos += rec_len
        if name_bytes in (b"\x00", b"\x01"):
            continue
        name = name_bytes.decode("ascii", errors="strict").split(";", 1)[0]
        target = dest / name
        if (flags & 0x02) != 0:
            count += _extract_dir(handle, stride, offset, child_lba, child_size, target)
            continue
        if stride == RAW_SECTOR_SIZE and name.lower().endswith(".str"):
            sectors = (child_size + USER_SECTOR_SIZE - 1) // USER_SECTOR_SIZE
            payload = _read_raw_sectors(handle, stride, child_lba, sectors)
        else:
            payload = _read_user_sectors(handle, stride, offset, child_lba, child_size)
        target.write_bytes(payload)
        count += 1
    return count


def _strip_iso_version(name: str) -> str:
    return name.split(";", 1)[0].lower()


def _is_extracted_disc_dir(source: Path) -> bool:
    if not source.is_dir():
        return False
    names = {_strip_iso_version(p.name) for p in source.iterdir()}
    return "system.cnf" in names and "slus_004.22" in names


def extract(source: Path, output: Path) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    if _is_extracted_disc_dir(source):
        if output.exists():
            print(f"Preserving existing extracted directory {output}")
            return
        with tempfile.TemporaryDirectory(dir=output.parent) as temp:
            tree = Path(temp) / "disc"
            shutil.copytree(source, tree)
            file_count = sum(1 for p in tree.rglob("*") if p.is_file())
            tree.rename(output)
        print(f"Copied {file_count} extracted files into {output}")
        return
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        stage = Path(temp)
        if source.is_file() and source.suffix.lower() == ".chd":
            source = unpack_chd(source, stage)
        if source.suffix.lower() in {".bin", ".img", ".iso"} and source.is_file():
            track = source
        else:
            _, tracks = cue_tracks(source)
            track = tracks[0]

        if output.exists():
            print(f"Preserving existing extracted directory {output}")
            return

        tree = stage / "disc"
        with track.open("rb") as handle:
            stride, offset = _detect_sector_layout(handle)
            pvd = _read_user_sectors(
                handle, stride, offset, PVD_SECTOR, USER_SECTOR_SIZE
            )
            root_lba = struct.unpack_from("<I", pvd, 156 + 2)[0]
            root_size = struct.unpack_from("<I", pvd, 156 + 10)[0]
            file_count = _extract_dir(handle, stride, offset, root_lba, root_size, tree)
        tree.rename(output)
    print(f"Extracted {file_count} files into {output}")


if __name__ == "__main__":
    try:
        if len(sys.argv) == 2:
            print(resolve_disc(sys.argv[1]))
        elif len(sys.argv) == 3:
            extract(Path(sys.argv[1]), Path(sys.argv[2]))
        else:
            raise ValueError("usage: disc_source.py <disc> [<output_dir>]")
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
