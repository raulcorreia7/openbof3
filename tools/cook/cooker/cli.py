"""Command-line interface for the OpenBOF3 asset cooker."""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from .model import CookError
from .readers import extract_pack, inspect_pack, verify_pack
from .writers import cook_pack


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="openbof_cook",
        description="OpenBOF3 deterministic mod asset validator & .pk4 pack cooker.",
    )
    sub = parser.add_subparsers(dest="command", required=True)

    p_cook = sub.add_parser(
        "cook", help="Validate and cook a source mod directory into a .pk4 pack."
    )
    p_cook.add_argument(
        "source",
        type=Path,
        help="Source mod directory containing pack.toml or mod.toml.",
    )
    p_cook.add_argument("-o", "--output", type=Path, help="Output .pk4 archive path.")
    p_cook.add_argument(
        "--validate-only",
        action="store_true",
        help="Validate source folder without writing .pk4.",
    )
    p_cook.add_argument(
        "--compression-level",
        type=int,
        default=6,
        help="Deflate level (0-9, default 6).",
    )
    p_cook.add_argument(
        "--strict-refs",
        action="store_true",
        help="Require all prototype cross-references to resolve inside this pack.",
    )
    p_cook.add_argument(
        "--emit-manifest",
        type=Path,
        help="Optional sidecar path to write cook_manifest.json.",
    )
    p_cook.add_argument(
        "--json", action="store_true", help="Print manifest summary as JSON."
    )

    p_verify = sub.add_parser(
        "verify", help="Verify .pk4 archive integrity and SHA-256 checksums."
    )
    p_verify.add_argument("pack", type=Path, help="Path to .pk4 archive.")
    p_verify.add_argument(
        "--json", action="store_true", help="Print verified manifest as JSON."
    )

    p_inspect = sub.add_parser("inspect", help="Inspect a cooked .pk4 pack summary.")
    p_inspect.add_argument("pack", type=Path, help="Path to .pk4 archive.")
    p_inspect.add_argument(
        "--json", action="store_true", help="Print inspection output as JSON."
    )

    p_extract = sub.add_parser(
        "extract", help="Safely extract a cooked .pk4 pack to a directory."
    )
    p_extract.add_argument("pack", type=Path, help="Path to .pk4 archive.")
    p_extract.add_argument(
        "-o", "--output", type=Path, required=True, help="Destination directory."
    )
    p_extract.add_argument(
        "--no-verify",
        action="store_true",
        help="Skip SHA-256 verification before extracting.",
    )

    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)

    try:
        if args.command == "cook":
            manifest = cook_pack(
                args.source,
                args.output,
                validate_only=args.validate_only,
                compression_level=args.compression_level,
                strict_refs=args.strict_refs,
                emit_manifest=args.emit_manifest,
            )
            if args.json:
                print(json.dumps(manifest, indent=2, sort_keys=True))
            else:
                mode = "Validated" if args.validate_only else f"Cooked -> {args.output}"
                print(
                    f"{mode} [{manifest['pack']['id']} v{manifest['pack']['version']}] "
                    f"entries={len(manifest['entries'])} sha256={manifest['pack_sha256'][:16]}..."
                )
            return 0

        if args.command == "verify":
            manifest = verify_pack(args.pack)
            if args.json:
                print(json.dumps(manifest, indent=2, sort_keys=True))
            else:
                print(
                    f"OK [{manifest['pack']['id']} v{manifest['pack']['version']}] "
                    f"entries={len(manifest['entries'])} pack_sha256={manifest['pack_sha256']}"
                )
            return 0

        if args.command == "inspect":
            summary = inspect_pack(args.pack)
            if args.json:
                print(json.dumps(summary, indent=2, sort_keys=True))
            else:
                p = summary["pack"]
                print(f"Pack:        {p['id']} v{p['version']} ({p['type']})")
                print(f"Entries:     {summary['entry_count']}")
                print(
                    f"Size:        {summary['compressed_bytes']} / {summary['uncompressed_bytes']} bytes"
                )
                print(f"SHA-256:     {summary['pack_sha256']}")
                if summary["prototype_counts"]:
                    print(f"Prototypes:  {summary['prototype_counts']}")
            return 0

        if args.command == "extract":
            extract_pack(args.pack, args.output, verify=not args.no_verify)
            print(f"Extracted {args.pack} -> {args.output}")
            return 0
    except CookError as exc:
        print(f"openbof_cook: error: {exc}", file=sys.stderr)
        return 1

    return 1
