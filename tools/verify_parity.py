#!/usr/bin/env python3
"""Differential parity harness comparing openbof against bof3-enhanced."""

from __future__ import annotations

import sys

from verify_parity_lib import (
    Route,
    _paeth_predictor,
    advance_position,
    artifacts,
    check_checkpoints,
    compare_audio,
    compare_captures,
    compare_pngs,
    decode_png_rgba,
    encode_png_rgba,
    expand_enhanced_route,
    headless_env,
    main,
    parse_args,
    resize_nearest,
    run_checks,
    run_enhanced,
    run_openbof,
)

__all__ = [
    "Route",
    "_paeth_predictor",
    "advance_position",
    "artifacts",
    "check_checkpoints",
    "compare_audio",
    "compare_captures",
    "compare_pngs",
    "decode_png_rgba",
    "encode_png_rgba",
    "expand_enhanced_route",
    "headless_env",
    "main",
    "parse_args",
    "resize_nearest",
    "run_checks",
    "run_enhanced",
    "run_openbof",
]


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
