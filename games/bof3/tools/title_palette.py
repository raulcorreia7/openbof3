#!/usr/bin/env python3
"""Build a local title recolour from the player's extracted USA DEMO.EMI."""

import argparse
import hashlib
import struct
from pathlib import Path

ARCHIVE_SHA256 = "f6b78a0e20bab226ede71b2ad374042deb892f2bd39b72493b3466b26ca24af3"
PALETTE = struct.Struct("<2048H")
MANIFEST = """[pack]
id = "sample.title_palette"
version = "1.0.0"
requires_sdk = "1.0.0"
type = "mod"
title = "Title palette swap"

[dependencies]
"bof3.base" = "0.1.0"
"""


def swap_channels(color: int) -> int:
    """Keep the original green, transparency and semi-transparency bits."""
    return (color & 0x83E0) | ((color & 31) << 10) | ((color >> 10) & 31)


def build(archive: Path, output: Path) -> None:
    # Slot 7 starts at 0xda000 in this exact disc revision.
    with archive.open("rb") as source:
        if hashlib.file_digest(source, "sha256").hexdigest() != ARCHIVE_SHA256:
            raise ValueError(f"{archive} does not match USA BIN/ETC/DEMO.EMI")
        source.seek(0xDA000)
        colors = PALETTE.unpack(source.read(PALETTE.size))
    payload = PALETTE.pack(*map(swap_channels, colors))
    output.mkdir(parents=True, exist_ok=False)
    overlay = output / "emi/bin/etc/demo.emi/7.bin"
    overlay.parent.mkdir(parents=True)
    overlay.write_bytes(payload)
    (output / "pack.toml").write_text(MANIFEST, encoding="utf-8")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="Extracted BIN/ETC/DEMO.EMI")
    parser.add_argument("--out", type=Path, required=True, help="New pack directory")
    args = parser.parse_args()
    try:
        build(args.archive, args.out)
    except (OSError, ValueError, struct.error) as error:
        parser.error(str(error))
    print(f"Created {args.out}")


if __name__ == "__main__":
    main()
