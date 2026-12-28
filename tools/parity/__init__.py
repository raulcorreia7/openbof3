"""Differential parity comparison helpers for OpenBOF captures and oracle traces."""

from .checks import (
    DiffOracle,
    check_scenario_coverage,
    compare_oracle_traces,
    load_oracle_trace,
)
from .runners import (
    ACT1_VERTICAL_SLICE_STAGES,
    PARITY_SCENARIOS,
    PINNED_DECOMP_REVISION,
    SAVE_LOAD_CONTINUITY_STAGES,
    DecompReferenceConfig,
    resolve_decomp_reference_config,
    run_decomp_reference,
    verify_decomp_revision,
)

__all__ = [
    "ACT1_VERTICAL_SLICE_STAGES",
    "PARITY_SCENARIOS",
    "PINNED_DECOMP_REVISION",
    "SAVE_LOAD_CONTINUITY_STAGES",
    "DecompReferenceConfig",
    "DiffOracle",
    "check_scenario_coverage",
    "compare_oracle_traces",
    "load_oracle_trace",
    "resolve_decomp_reference_config",
    "run_decomp_reference",
    "verify_decomp_revision",
]
