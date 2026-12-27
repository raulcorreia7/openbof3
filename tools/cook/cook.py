#!/usr/bin/env python3
"""OpenBOF3 fast, deterministic mod asset validator & .zip pack cooker.

Validates plain source mod directories (TOML + PNG + WAV/OGG + Luau) and cooks them into
byte-for-byte deterministic runtime .zip packs with embedded cook_manifest.json and
per-file + aggregate SHA-256 checksums.
"""

from __future__ import annotations

from cooker.cli import main

if __name__ == "__main__":
    raise SystemExit(main())
