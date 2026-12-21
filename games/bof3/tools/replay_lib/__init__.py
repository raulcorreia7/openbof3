"""Cohesive package modules behind the ``replay`` harness."""

import image_trace as image_trace
from disc_source import cue_tracks as cue_tracks
from disc_source import resolve_disc as resolve_disc

from .audit import audit, audit_captures, audit_file, audit_trial
from .cli import main
from .model import BUTTONS, ENVIRONMENT, REPLAYS, ROOT, VANILLA
from .recording import (
    check_client_timeline,
    digest,
    expected_checkpoints,
    recording,
    resident_top_at,
)
from .trial import play, preflight, trial_result

__all__ = [
    "BUTTONS",
    "ENVIRONMENT",
    "REPLAYS",
    "ROOT",
    "VANILLA",
    "audit",
    "audit_captures",
    "audit_file",
    "audit_trial",
    "check_client_timeline",
    "cue_tracks",
    "digest",
    "expected_checkpoints",
    "image_trace",
    "main",
    "play",
    "preflight",
    "recording",
    "resident_top_at",
    "resolve_disc",
    "trial_result",
]
