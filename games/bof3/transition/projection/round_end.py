"""Battle/03 round-end recovery, poison follow-ups and turn regeneration."""

from pathlib import Path

from . import Projection, bridge, remove_handlers

BATTLE = "src/overlays/battle/battle/03"
HANDLERS = (
    "static u8 Battle_RecoverPartySleep",
    "static u8 Battle_RecoverEnemySleep",
    "static u8 Battle_RecoverPartyConfusion",
    "static u8 Battle_RecoverEnemyConfusion",
    "static u8 Battle_ApplyPartyPoison",
    "static u8 Battle_ApplyTurnDamage",
)
SHARED = (
    "static inline u8 Battle_RecoverPartyStatus(u16 status_bit, u32 multi_msg, u32 single_msg)",
    "static inline u8 Battle_RecoverEnemyStatus(u16 status_bit, u32 multi_msg, u32 single_msg)",
)


def _remove_shared(text: str, signature: str) -> str:
    anchor = signature + " {\n"
    if text.count(signature) != 1 or text.count(anchor) != 1:
        raise ValueError("unexpected round end shared recovery helper")
    start = text.index(anchor)
    end = text.index("\n}\n", start) + 3
    block = text[start:end]
    if "MATCH " in block or "\nstatic " in block:
        raise ValueError("unexpected round end shared recovery boundary")
    return text[:start] + text[end:]


def install(out: Projection) -> None:
    path = f"{BATTLE}/battle_round_end.c"
    text = out.current(path)
    if "session_round_end.h" in text:
        raise ValueError("round end source is already projected")
    for signature in HANDLERS:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(f"expected one round end handler: {signature}")
    text = remove_handlers(text, *HANDLERS)
    for signature in SHARED:
        text = _remove_shared(text, signature)
    if "Battle_RecoverPartyStatus" in text or "Battle_RecoverEnemyStatus" in text:
        raise ValueError("round end shared recovery helper remained")
    for kept in (
        "MATCH static void Battle_UpdateRoundEnd",
        "MATCH static u8 Battle_EndRound",
        "MATCH static u8 Battle_HatchEggMembers",
        "MATCH static u8 Battle_StepBattlers",
        "MATCH static u8 Battle_GetActionLock",
    ):
        if text.count(kept + "(") != 1:
            raise ValueError(f"missing round end provider: {kept}")
    out.files[path] = text.rstrip() + "\n\n" + bridge("round_end.inc")
    out.headers(Path(path).parent.as_posix(), "session_round_end.h")
