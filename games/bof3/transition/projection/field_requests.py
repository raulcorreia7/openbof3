"""Field mode request eligibility, leader switch, menu, camera look and scene camera gates."""

from . import MODE, Projection, bridge, remove_handlers


def install(out: Projection) -> None:
    path = f"{MODE}/game_requests.c"
    text = out.current(path)
    if "session_field_requests" in text or "field_requests.inc" in text:
        raise ValueError(f"field requests source is already projected in {path}")
    if text.count('#include "engine/game/00/game_00.h"') != 1:
        raise ValueError(f"unexpected field request include in {path}")
    if "Game_GetInput" in text:
        raise ValueError(
            f"field requests must be projected after party.field in {path}"
        )

    handlers = (
        "bool Game_LeaderSwitchRequest",
        "bool Game_MenuRequestField",
        "static s32 Game_CanAcceptFieldRequest",
        "bool Game_CameraLookRequest",
        "bool Game_SceneCameraRequest",
    )
    for signature in handlers:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(
                f"unexpected field request definition of {signature} in {path}"
            )

    remaining = remove_handlers(text, *handlers)
    if (
        remaining.count("MATCH ") != 1
        or remaining.count("MATCH s8 Game_FindRockAhead(") != 1
    ):
        raise ValueError(f"unhandled field request provider in {path}")

    out.headers(MODE, "session_field_requests.h")
    out.files[path] = remaining + "\n" + bridge("field_requests.inc")
