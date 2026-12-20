"""Battle reward experience, recipient mapping and top-level enemy targeting."""

from pathlib import Path

from . import Projection, bridge, remove_handlers

PATH = "src/overlays/battle/battle/03/battle_party_stats.c"
MOVED = (
    "s32 Battle_GivePartyExp",
    "static u8 Battle_IsExpRecipient",
    "u8 Battle_GetCharacterSlot",
    "s32 Battle_WrapTargetIndex",
    "void Battle_PickTopLevelEnemy",
)
KEPT = (
    "static void* Battle_GetBattlerRecord",
    "void Battle_UpdateBlink",
    "void Battle_PlayEffectSE",
    "void Battle_SaveMemberStats",
)


def install(out: Projection) -> None:
    path = PATH
    text = out.current(path)
    if "BATTLE_REWARDS" in text or "session_battle_rewards" in text:
        raise ValueError("battle rewards source is already projected")
    for signature in MOVED:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(
                f"unexpected battle rewards handler in {path}: {signature}"
            )
    for signature in KEPT:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(f"missing neighboring handler in {path}: {signature}")

    text = remove_handlers(text, *MOVED)
    for signature in MOVED:
        if f"MATCH {signature}(" in text:
            raise ValueError(f"battle rewards handler remained in {path}: {signature}")
    for signature in KEPT:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(f"neighboring handler changed in {path}: {signature}")
    if text.count("Battle_IsExpRecipient") != 1:
        raise ValueError(f"missing exp recipient forward declaration in {path}")

    folder = Path(path).parent.as_posix()
    out.headers(folder, "session_battle_rewards.h")
    out.files[path] = text.rstrip() + "\n\n" + bridge("battle_rewards.inc")
