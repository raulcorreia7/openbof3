"""Battle/03 damage number layout, lifecycle timing and rolling digit animation."""

import re
from pathlib import Path

from . import Projection, bridge, remove_handlers

BATTLE = "src/overlays/battle/battle/03"

HANDLERS = (
    "void Battle_UpdateDamageNumber",
    "void Battle_StartDamageNumber",
    "void Battle_HoldDamageNumber",
    "void Battle_RiseDamageNumber",
    "void Battle_BounceDamageNumber",
    "void Battle_EndDamageNumber",
)

ROLLING_MARKER = "/* This module draws digit glyphs at signed y coordinates. */"
ROLLING_SIGNATURE = "MATCH static void Battle_DrawRollingDigits(u8 palette)"
ROLLING_FORWARD = "static void Battle_DrawRollingDigits(u8 palette);"


def damage_numbers(out: Projection) -> None:
    """Move every damage-number transition behind the DamageNumbers policy."""
    path = f"{BATTLE}/battle_damage_numbers.c"
    text = out.current(path)
    if "session_damage_numbers.h" in text or "DamageNumbersStartInput" in text:
        raise ValueError(f"damage numbers already projected in {path}")
    if text.count(ROLLING_FORWARD) != 1:
        raise ValueError(f"missing rolling digit forward declaration in {path}")
    if text.count(ROLLING_MARKER) != 1:
        raise ValueError(f"missing rolling digit provider in {path}")

    start = text.index(ROLLING_MARKER)
    rolling = text[start:]
    if rolling.count("MATCH ") != 1 or rolling.count(ROLLING_SIGNATURE) != 1:
        raise ValueError(f"unexpected rolling digit provider in {path}")
    if "typedef struct" not in rolling or "} BattleDigitRoll;" not in rolling:
        raise ValueError(f"unexpected rolling digit view in {path}")
    if not rolling.rstrip().endswith("}"):
        raise ValueError(f"unexpected rolling digit boundary in {path}")
    text = text[:start].rstrip() + "\n"

    for signature in HANDLERS:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(f"expected one {signature} in {path}")
    if text.count("MATCH ") != len(HANDLERS):
        raise ValueError(f"unexpected damage number handlers in {path}")
    text = remove_handlers(text, *HANDLERS)
    if "MATCH " in text:
        raise ValueError(f"unhandled damage number provider in {path}")

    table_path = f"{BATTLE}/battle_drop_chances.c"
    table = out.current(table_path)
    pattern = r"StepHandlers5 g_BattleDamageNumberStepHandlers = \{([^}]+)\};"
    matches = re.findall(pattern, table)
    if len(matches) != 1 or re.findall(r"Battle_\w+", matches[0]) != [
        name.split()[1] for name in HANDLERS[1:]
    ]:
        raise ValueError("unexpected damage number dispatch")
    out.files[table_path] = re.sub(pattern, "", table)
    out.files[path] = text.rstrip() + "\n\n" + bridge("damage_numbers.inc")
    out.headers(Path(path).parent.as_posix(), "session_damage_numbers.h")


def install(out: Projection) -> None:
    damage_numbers(out)
