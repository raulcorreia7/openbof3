"""Shared repository paths and image identifiers for the source-map index."""

from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
REVISION = "b052e6127e818f5d84f0fb67c130ef404e1e3d2b"
OUTPUT = ROOT / "build/linux-sdl-gpu/reference/source-map.sqlite"
SCENE = "emi/scenario/scena00/00"
GAME = "emi/etc/game/00"
EXE = "exe/slus_004_22"
