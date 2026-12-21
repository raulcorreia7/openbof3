"""Command-line interface for the source-map generator."""

import argparse
from pathlib import Path

from .build import build
from .model import OUTPUT


def main(argv: list[str] | None = None) -> int:
    cli = argparse.ArgumentParser(
        description="Index selected metadata from the pinned Enhanced C source without a checkout."
    )
    cli.add_argument("decomp", type=Path)
    args = cli.parse_args(argv)
    build(args.decomp, OUTPUT)
    return 0
