"""Replay a pinned USA controller stream twice with independent profiles and exact comparisons."""

from __future__ import annotations

from replay_runner.cli import main

if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise SystemExit(f"replay failed: {error}") from error
