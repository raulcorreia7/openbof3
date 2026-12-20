#!/usr/bin/env python3
"""Verify one local Studio edition, then launch the client with its texture packs."""

import argparse
import hashlib
import json
import os
import zipfile
from pathlib import Path

import tomllib


def texture_packs(catalog: Path) -> list[Path]:
    data = json.loads(catalog.read_bytes())
    if data["version"] != 1 or data["scale"] != 4:
        raise ValueError("expected a v1 catalog at scale 4")
    selected = []
    seen = set()
    for entry in data["packs"]:
        name = entry["file"]
        if Path(name).name != name or not name.endswith(".pk4"):
            raise ValueError(f"expected a local PK4 filename, got {name!r}")
        keys = entry["textures"]
        if not keys:
            continue  # Display profiles have no texture payload.
        path = catalog.parent / name
        with path.open("rb") as source:
            if os.fstat(source.fileno()).st_size != entry["bytes"]:
                raise ValueError(f"{name} size differs from catalog")
            if hashlib.file_digest(source, "sha256").hexdigest() != entry["sha256"]:
                raise ValueError(f"{name} checksum differs from catalog")
            with zipfile.ZipFile(source) as archive:
                if archive.getinfo("mod.toml").file_size > 65536:
                    raise ValueError(f"{name} has an oversized manifest")
                manifest = tomllib.loads(archive.read("mod.toml").decode())
                if (
                    manifest["api_version"] != 1
                    or manifest["id"] != path.stem
                    or manifest["textures"] is not True
                ):
                    raise ValueError(f"{name} is not a v1 texture pack")
                actual = [
                    Path(p).stem
                    for p in archive.namelist()
                    if p.startswith("media/render/") and p.endswith(".png")
                ]
        if (
            sorted(actual) != sorted(keys)
            or len(set(keys)) != len(keys)
            or seen.intersection(keys)
        ):
            raise ValueError(f"{name} has mismatched or duplicate texture keys")
        seen.update(keys)
        selected.append(path)
    if not selected:
        raise ValueError("no texture packs in catalog")
    print(f"Verified {len(selected)} texture packs with {len(seen)} keys", flush=True)
    return selected


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("catalog", type=Path)
    parser.add_argument(
        "client", nargs=argparse.REMAINDER, help="optional executable and arguments"
    )
    args = parser.parse_args()
    try:
        packs = texture_packs(args.catalog)
        if args.client:
            host, *options = args.client
            mods = [arg for path in packs for arg in ("--mod", str(path))]
            os.execvp(host, [host, *mods, *options])
    except (OSError, KeyError, TypeError, ValueError, zipfile.BadZipFile) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
