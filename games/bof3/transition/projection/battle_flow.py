"""Battle/03 result and field-return flow."""

from pathlib import Path

from . import Projection, bridge, remove_handlers

BATTLE = "src/overlays/battle/battle/03"
PATH = f"{BATTLE}/battle_result.c"

MOVED = (
    "void Battle_ResultFormEndBegin",
    "void Battle_ResultFormEndSpawn",
    "void Battle_LoadEndOverlay",
    "void Battle_ResultVictoryStart",
    "void Battle_ResultVictoryWait",
    "void Battle_ResultDefeatStart",
    "void Battle_ResultDefeatWait",
    "void Battle_ReloadPartySprites",
    "void Battle_ReloadAreaAudio",
    "void Battle_WaitAreaReload",
    "void Battle_ReloadFieldText",
    "void Battle_ReloadMusicBank",
    "void Battle_WriteBackParty",
    "void Battle_ResultWaitWindow",
)
KEPT = (
    "void Battle_UpdateResult",
    "void Battle_RunResultFormEnd",
    "void Battle_RunResultVictory",
    "void Battle_RunResultDefeat",
    "void Battle_RunResultReload",
    "void Battle_RunResultWriteBack",
)


def install(out: Projection) -> None:
    text = out.current(PATH)
    if "session_battle_flow" in text or "battle_flow_" in text:
        raise ValueError("battle result source is already projected")
    for signature in MOVED:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(
                f"expected one battle result handler in {PATH}: {signature}"
            )
    for signature in KEPT:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(f"missing battle result dispatch in {PATH}: {signature}")
    if text.count("MATCH ") != len(MOVED) + len(KEPT):
        raise ValueError(f"unexpected battle result handlers in {PATH}")

    text = remove_handlers(text, *MOVED)
    for signature in MOVED:
        if f"MATCH {signature}(" in text:
            raise ValueError(f"battle result handler remained in {PATH}: {signature}")
    for signature in KEPT:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(f"battle result dispatch changed in {PATH}: {signature}")
    if text.count("MATCH ") != len(KEPT):
        raise ValueError(f"unhandled battle result provider in {PATH}")

    out.headers(Path(PATH).parent.as_posix(), "session_battle_flow.h")
    out.files[PATH] = text.rstrip() + "\n\n" + bridge("battle_flow.inc")
