"""Cohesive package modules behind the ``verify_parity`` harness."""

from .checks import check_checkpoints, compare_audio, compare_captures, run_checks
from .cli import main, parse_args
from .png import (
    _paeth_predictor,
    compare_pngs,
    decode_png_rgba,
    encode_png_rgba,
    resize_nearest,
)
from .route import Route, advance_position, artifacts, expand_enhanced_route
from .runners import headless_env, run_enhanced, run_openbof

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
