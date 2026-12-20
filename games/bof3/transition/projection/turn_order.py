"""Battle turn-order ranks, preemptive detection and able checks."""

from pathlib import Path

from . import Projection, bridge, remove_handlers


def install(out: Projection) -> None:
    path = "src/overlays/battle/battle/03/battle_turn_order.c"
    # Compose after battle.combat(out), which keeps the ex_turn agility checks.
    text = out.files[path] if path in out.files else out.source(path)
    if "session_turn_order.h" in text or "session_turn_order_able" in text:
        raise ValueError("turn-order source is already projected")
    protected = (
        "MATCH static u8 Battle_IsPartyAgilityHigh",
        "MATCH static u8 Battle_IsEnemyAgilityHigh",
    )
    before = tuple(text.count(anchor) for anchor in protected)
    for signature in (
        "void Battle_BuildTurnOrder",
        "u8 Battle_FlagPreemptiveTurns",
        "static u8 Battle_IsBattlerAble",
        "static u32 Battle_FindLevelThreshold",
    ):
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(f"unexpected turn-order definition of {signature}")
    text = remove_handlers(
        text,
        "void Battle_BuildTurnOrder",
        "u8 Battle_FlagPreemptiveTurns",
        "static u8 Battle_IsBattlerAble",
        "static u32 Battle_FindLevelThreshold",
    )
    if tuple(text.count(anchor) for anchor in protected) != before:
        raise ValueError("turn-order projection changed ex_turn handlers")
    folder = Path(path).parent.as_posix()
    out.headers(folder, "session_turn_order.h")
    out.files[path] = text + "\n" + bridge("turn_order.inc")
