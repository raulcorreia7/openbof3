"""Replay a pinned USA controller stream twice with independent profiles and exact comparisons."""

from __future__ import annotations

from replay_lib import (
    BUTTONS,
    ENVIRONMENT,
    REPLAYS,
    ROOT,
    VANILLA,
    audit,
    audit_captures,
    audit_file,
    audit_trial,
    check_client_timeline,
    cue_tracks,
    digest,
    expected_checkpoints,
    image_trace,
    main,
    play,
    preflight,
    recording,
    resident_top_at,
    resolve_disc,
    trial_result,
)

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


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise SystemExit(f"replay failed: {error}") from error
