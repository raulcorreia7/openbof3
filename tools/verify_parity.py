#!/usr/bin/env python3
"""Differential parity harness comparing openbof against bof3-enhanced."""

from __future__ import annotations

import sys

from parity.cli import main

if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
