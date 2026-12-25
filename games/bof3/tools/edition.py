#!/usr/bin/env python3
"""Verify one local texture edition, then launch the client with its texture packs."""

import argparse
import hashlib
import json
import os
import re
import tomllib
import zipfile
from pathlib import Path

TEXTURE_KEY = re.compile(r"[1-9][0-9]*x[1-9][0-9]*-[0-9a-f]{16}")
MANIFEST_LIMIT = 65536


def _is_texture_key(value: object) -> bool:
    return isinstance(value, str) and TEXTURE_KEY.fullmatch(value) is not None


def _verified_manifest(path: Path, entry: dict) -> tuple[dict, list[str], dict | None]:
    with path.open("rb") as source:
        if os.fstat(source.fileno()).st_size != entry["bytes"]:
            raise ValueError(f"{path.name} size differs from catalog")
        if hashlib.file_digest(source, "sha256").hexdigest() != entry["sha256"]:
            raise ValueError(f"{path.name} checksum differs from catalog")
        with zipfile.ZipFile(source) as archive:
            if archive.getinfo("mod.toml").file_size > MANIFEST_LIMIT:
                raise ValueError(f"{path.name} has an oversized manifest")
            manifest = tomllib.loads(archive.read("mod.toml").decode())
            members = archive.namelist()
            profile = None
            if not entry["textures"] and "profile.toml" in members:
                if archive.getinfo("profile.toml").file_size > MANIFEST_LIMIT:
                    raise ValueError(f"{path.name} has an oversized profile")
                profile = tomllib.loads(archive.read("profile.toml").decode())
            return manifest, members, profile


def _validate_profile_pack(
    name: str,
    path: Path,
    manifest: dict,
    members: list[str],
    settings: dict | None,
    current_profile: Path | None,
) -> Path | None:
    if (
        manifest.get("api_version") != 1
        or manifest.get("id") != path.stem
        or manifest.get("profile") != "profile.toml"
        or settings is None
        or settings.get("schema_version") != 2
        or "textures" in manifest
        or any(member.startswith("media/render/") for member in members)
    ):
        raise ValueError(f"{name} is not a v1 display profile")
    # Lighting variants also request a 4x display. Inspect the declared
    # options so renaming an edition never changes the chosen profile.
    display = settings.get("display", {})
    if not isinstance(display, dict):
        raise ValueError(f"{name} has malformed display settings")  # noqa: TRY004
    if "atmosphere" in display:
        return current_profile
    if current_profile is not None:
        raise ValueError("expected at most one display profile for 4x rendering")
    return path


def _validate_texture_pack(
    name: str,
    path: Path,
    manifest: dict,
    members: list[str],
    keys: list,
    seen: set[str],
) -> None:
    if (
        manifest.get("api_version") != 1
        or manifest.get("id") != path.stem
        or manifest.get("textures") is not True
    ):
        raise ValueError(f"{name} is not a v1 texture pack")
    actual = [
        p.removeprefix("media/render/").removesuffix(".png")
        for p in members
        if p.startswith("media/render/") and p.endswith(".png")
    ]
    if not all(_is_texture_key(key) for key in [*keys, *actual]):
        raise ValueError(f"{name} has non-canonical texture filenames")
    if (
        sorted(actual) != sorted(keys)
        or len(set(keys)) != len(keys)
        or seen.intersection(keys)
    ):
        raise ValueError(f"{name} has mismatched or duplicate texture keys")
    seen.update(keys)


def _verify_catalog(catalog: Path) -> tuple[list[Path], Path | None, int]:
    data = json.loads(catalog.read_bytes())
    if data["version"] != 1 or data["scale"] != 4:
        raise ValueError("expected a v1 catalog at scale 4")
    selected = []
    seen: set[str] = set()
    profile = None
    for entry in data["packs"]:
        name = entry["file"]
        if Path(name).name != name or not name.endswith(".pk4"):
            raise ValueError(f"expected a local PK4 filename, got {name!r}")
        keys = entry["textures"]
        if not isinstance(keys, list):
            raise TypeError(f"{name} texture keys must be a list")
        path = catalog.parent / name
        manifest, members, settings = _verified_manifest(path, entry)
        if not keys:
            profile = _validate_profile_pack(
                name, path, manifest, members, settings, profile
            )
            continue
        _validate_texture_pack(name, path, manifest, members, keys, seen)
        selected.append(path)
    if not selected:
        raise ValueError("no texture packs in catalog")
    return selected, profile, len(seen)


def texture_packs(catalog: Path) -> list[Path]:
    selected, _, key_count = _verify_catalog(catalog)
    print(f"Verified {len(selected)} texture packs with {key_count} keys", flush=True)
    return selected


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--profile",
        action="store_true",
        help="load the base 4x profile, excluding optional lighting variants",
    )
    parser.add_argument("catalog", type=Path)
    parser.add_argument(
        "client", nargs=argparse.REMAINDER, help="optional executable and arguments"
    )
    args = parser.parse_args()
    try:
        packs, profile, key_count = _verify_catalog(args.catalog)
        if args.profile and profile is None:
            raise ValueError("catalog has no display profile")
        print(f"Verified {len(packs)} texture packs with {key_count} keys", flush=True)
        if args.client:
            host, *options = args.client
            mods = [arg for path in packs for arg in ("--mod", str(path))]
            if args.profile:
                mods.extend(("--mod", str(profile)))
            os.execvp(host, [host, *mods, *options])
    except (OSError, KeyError, TypeError, ValueError, zipfile.BadZipFile) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
