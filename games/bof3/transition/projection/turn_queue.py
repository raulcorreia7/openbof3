"""Battle/03 turn queue cancellation, insertion, attack commands and reprisal rules."""

from pathlib import Path

from . import Projection, bridge, remove_handlers

BATTLE = "src/overlays/battle/battle/03"


def install(out: Projection) -> None:
    path = f"{BATTLE}/battle_turn_queue.c"
    text = out.current(path)
    if "session_turn_queue" in text:
        raise ValueError(f"turn queue source is already projected in {path}")
    if text.count('#include "hooks/mods.h"') != 1:
        raise ValueError(f"unexpected hook include in {path}")

    rotations = (
        "MATCH void Effect_RotatePosition(",
        "MATCH void Battle_RotateEscapeVelocity(",
    )
    handlers = (
        "void Battle_CancelTurn",
        "void Battle_InsertTurnFirst",
        "void Battle_QueueAttackCommands",
        "u8 Battle_CanPartyReprisal",
    )
    for signature in handlers:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(f"unexpected turn queue definition of {signature}")
    for anchor in rotations:
        if text.count(anchor) != 1:
            raise ValueError(f"missing rotation provider in {path}")

    text = remove_handlers(text, *handlers)
    if text.count("MATCH ") != len(rotations):
        raise ValueError(f"unhandled turn queue provider in {path}")
    for anchor in rotations:
        if text.count(anchor) != 1:
            raise ValueError(
                f"turn queue projection changed rotation provider in {path}"
            )

    out.headers(Path(path).parent.as_posix(), "session_turn_queue.h")
    out.files[path] = text + "\n" + bridge("turn_queue.inc")
