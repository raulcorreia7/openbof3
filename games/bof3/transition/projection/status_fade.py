"""Battle/03 status fade and screen flash/fade handler timing."""

import re

from . import Projection, bridge, remove_handlers

BATTLE = "src/overlays/battle/battle/03"

STATUS_HANDLERS = (
    "void Battle_StartStatusFade",
    "static void Battle_SpawnPartyEffect",
    "void Battle_SpawnActorEffects",
    "u8 Battle_RollStatusRecovery",
)

SCREEN_TABLES = (
    (
        "g_BattleScreenFlashStepHandlers",
        [
            "Battle_StartScreenFlash",
            "Battle_RaiseScreenFlash",
            "Battle_LowerScreenFlash",
        ],
    ),
    (
        "g_BattleScreenFadeStepHandlers",
        ["Battle_StartScreenFade", "Battle_RaiseScreenFade", "Battle_HoldScreenFade"],
    ),
    (
        "g_BattleScreenEffectModeStepHandlers",
        [
            "Battle_StartScreenEffect",
            "Battle_ScreenFlashWaitAnim",
            "Battle_ScreenFlashCountdown",
        ],
    ),
)


def current(out: Projection, path: str) -> str:
    """Reuse an earlier projection's output instead of reading the pin again."""
    return out.files[path] if path in out.files else out.source(path)


def replace_once(text: str, old: str, new: str, label: str) -> str:
    if text.count(old) != 1:
        raise ValueError(f"unexpected {label}")
    return text.replace(old, new)


def status_fade(out: Projection) -> None:
    """Keep each status effect, RNG draw and hook in its original order."""
    path = f"{BATTLE}/battle_status_fade.c"
    text = current(out, path)
    if text.count("MATCH ") != len(STATUS_HANDLERS):
        raise ValueError("unexpected status fade handlers")
    for signature in STATUS_HANDLERS:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(f"expected one {signature} in battle_status_fade.c")
    text = remove_handlers(text, *STATUS_HANDLERS)
    if "MATCH " in text:
        raise ValueError("unhandled status fade provider")
    out.files[path] = text.rstrip() + "\n\n" + bridge("status_fade.inc")


def screen_handlers(out: Projection) -> None:
    """Freeze the three screen timing tables without reordering their callbacks."""
    path = f"{BATTLE}/battle_screen_flash_step_handlers.c"
    text = current(out, path)
    for name, expected in SCREEN_TABLES:
        pattern = rf"^StepHandlers3 {name} = \{{([^}}]*)\}};"

        def freeze(
            match: re.Match[str], name: str = name, expected: list[str] = expected
        ) -> str:
            handlers = [
                item.strip() for item in match.group(1).split(",") if item.strip()
            ]
            if handlers != expected:
                raise ValueError(f"unexpected {name} callback order")
            return match.group(0).replace("StepHandlers3", "const StepHandlers3", 1)

        text, count = re.subn(pattern, freeze, text, flags=re.DOTALL | re.MULTILINE)
        if count != 1:
            raise ValueError(f"missing {name} in battle_screen_flash_step_handlers.c")
    out.files[path] = text

    header = f"{BATTLE}/battle_03.h"
    declarations = current(out, header)
    for name, _ in SCREEN_TABLES:
        pattern = rf"^extern StepHandlers3(\s+{name};)$"
        declarations, count = re.subn(
            pattern, r"extern const StepHandlers3\1", declarations, flags=re.MULTILINE
        )
        if count != 1:
            raise ValueError(f"missing {name} declaration in battle_03.h")
    out.files[header] = declarations


def screen_effects(out: Projection) -> None:
    """Retain every screen effect while reading its timing from StatusFade."""
    path = f"{BATTLE}/battle_screen_effects.c"
    text = current(out, path)
    text = replace_once(
        text,
        '#include "battle_03.h"\n',
        '#include "battle_03.h"\n#include "session_status_fade.h"\n',
        "battle screen effect includes",
    )

    for table, mode in (
        ("g_BattleScreenFlashStepHandlers", "g_BattleActiveEffect->header.mode"),
        ("g_BattleScreenFadeStepHandlers", "g_BattleActiveEffect->header.mode"),
        ("g_BattleScreenEffectModeStepHandlers", "SELF(PartyMember)->header.mode"),
    ):
        old = (
            "    StepHandlers3 handlers;\n\n"
            f"    handlers = {table};\n"
            f"    handlers.steps[{mode}]();\n"
        )
        new = (
            "    const StepHandlers3* handlers;\n\n"
            f"    handlers = &{table};\n"
            f"    handlers->steps[{mode}]();\n"
        )
        text = replace_once(text, old, new, f"{table} dispatch")

    text = replace_once(
        text,
        "MATCH void Battle_StartScreenFlash(void) {\n    BattleEffect* slot;\n",
        "MATCH void Battle_StartScreenFlash(void) {\n    BattleEffect* slot;\n    StatusFadeFlashStart start;\n",
        "screen flash start declaration",
    )
    text = replace_once(
        text,
        "    slot                 = g_BattleActiveEffect;\n"
        "    g_BattleMessageState = 1;\n"
        "    slot->arg.count      = 2;\n"
        "    slot->vars[0]        = 0x100;\n"
        "    slot->vars[1]        = 0;\n",
        "    slot                 = g_BattleActiveEffect;\n"
        "    g_BattleMessageState = 1;\n"
        "    start                = session_status_fade_flash_start();\n"
        "    slot->arg.count      = start.count;\n"
        "    slot->vars[0]        = start.offset;\n"
        "    slot->vars[1]        = start.shade;\n",
        "screen flash start timing",
    )

    text = replace_once(
        text,
        "MATCH void Battle_RaiseScreenFlash(void) {\n    BattleEffect* slot;\n    s32           shade;\n",
        "MATCH void Battle_RaiseScreenFlash(void) {\n"
        "    BattleEffect*        slot;\n"
        "    s32                  shade;\n"
        "    StatusFadeFlashRaise step;\n",
        "screen flash raise declaration",
    )
    text = replace_once(
        text,
        "    slot                     = g_BattleActiveEffect;\n"
        "    g_AreaCameraRefreshCount = 2;\n"
        "    slot->vars[1] += 8;\n"
        "    if (slot->arg.count != 0) {\n"
        "        slot->arg.count -= 1;\n"
        "        return;\n"
        "    }\n"
        "    slot->header.mode += 1;\n"
        "    g_BattleActiveEffect->arg.count = 2;\n",
        "    slot                     = g_BattleActiveEffect;\n"
        "    g_AreaCameraRefreshCount = 2;\n"
        "    step                     = session_status_fade_flash_raise(slot->arg.count, slot->vars[1]);\n"
        "    slot->vars[1]            = step.shade;\n"
        "    slot->arg.count          = step.count;\n"
        "    if (!step.advance) return;\n"
        "    slot->header.mode += 1;\n",
        "screen flash raise timing",
    )

    text = replace_once(
        text,
        "MATCH void Battle_LowerScreenFlash(void) {\n"
        "    BattleEffect* slot;\n"
        "    s32           shade;\n"
        "    u8            count;\n",
        "MATCH void Battle_LowerScreenFlash(void) {\n"
        "    BattleEffect*        slot;\n"
        "    s32                  shade;\n"
        "    StatusFadeFlashLower step;\n",
        "screen flash lower declaration",
    )
    text = replace_once(
        text,
        "    slot                     = g_BattleActiveEffect;\n"
        "    g_AreaCameraRefreshCount = 2;\n"
        "    slot->vars[1] -= 8;\n"
        "    count = slot->arg.count;\n"
        "    if (count != 0) {\n"
        "        slot->arg.count = count - 1;\n"
        "        return;\n"
        "    }\n"
        "    Effect_Reset();\n",
        "    slot                     = g_BattleActiveEffect;\n"
        "    g_AreaCameraRefreshCount = 2;\n"
        "    step                     = session_status_fade_flash_lower(slot->arg.count, slot->vars[1]);\n"
        "    slot->vars[1]            = step.shade;\n"
        "    slot->arg.count          = step.count;\n"
        "    if (!step.finished) return;\n"
        "    Effect_Reset();\n",
        "screen flash lower timing",
    )

    text = replace_once(
        text,
        "MATCH void Battle_StartScreenFade(void) {\n"
        "    PartyMember* work;\n\n"
        "    SELF(PartyMember)->arg.count = 0;\n",
        "MATCH void Battle_StartScreenFade(void) {\n"
        "    PartyMember* work;\n\n"
        "    SELF(PartyMember)->arg.count = session_status_fade_fade_start();\n",
        "screen fade start timing",
    )
    text = replace_once(
        text,
        "MATCH void Battle_RaiseScreenFade(void) {\n    u8 shade;\n    u8 next;\n",
        "MATCH void Battle_RaiseScreenFade(void) {\n    u8               shade;\n    StatusFadeFadeStep next;\n",
        "screen fade raise declaration",
    )
    text = replace_once(
        text,
        "    next                         = SELF(PartyMember)->arg.count + 1;\n"
        "    SELF(PartyMember)->arg.count = next;\n"
        "    if (next == 0xFFu) {\n",
        "    next                         = session_status_fade_fade_raise(SELF(PartyMember)->arg.count);\n"
        "    SELF(PartyMember)->arg.count = next.count;\n"
        "    if (next.finished) {\n",
        "screen fade raise timing",
    )

    text = replace_once(
        text,
        "    type                            = g_Battle.action->ability_id;\n"
        "    if ((g_AbilityTraits[type].mask & 0x200u) != 0u) {\n"
        "        Script_Select(0);\n"
        "    } else {\n"
        "        Script_Select(2);\n"
        "    }\n",
        "    type                            = g_Battle.action->ability_id;\n"
        "    Script_Select(session_status_fade_effect_script(g_AbilityTraits[type].mask));\n",
        "screen effect script selection",
    )
    text = replace_once(
        text,
        "        SELF(PartyMember)->header.mode++;\n"
        "        SELF(PartyMember)->arg.count = 0x10;\n",
        "        SELF(PartyMember)->header.mode++;\n"
        "        SELF(PartyMember)->arg.count = session_status_fade_effect_wait();\n",
        "screen effect wait timing",
    )
    text = replace_once(
        text,
        "MATCH void Battle_ScreenFlashCountdown(void) {\n"
        "    Script_AnimStepOnce();\n"
        "    if (--SELF(PartyMember)->arg.count == 0) {\n"
        "        g_Battle.flags |= BATTLE_STATE_UNK_5;\n"
        "        Effect_Reset();\n"
        "    }\n"
        "}\n",
        "MATCH void Battle_ScreenFlashCountdown(void) {\n"
        "    StatusFadeCountdown step;\n\n"
        "    Script_AnimStepOnce();\n"
        "    step = session_status_fade_effect_countdown(SELF(PartyMember)->arg.count);\n"
        "    SELF(PartyMember)->arg.count = step.count;\n"
        "    if (step.finished) {\n"
        "        g_Battle.flags |= BATTLE_STATE_UNK_5;\n"
        "        Effect_Reset();\n"
        "    }\n"
        "}\n",
        "screen effect countdown timing",
    )
    out.files[path] = text


def install(out: Projection) -> None:
    status_fade(out)
    screen_handlers(out)
    screen_effects(out)
    out.headers(BATTLE, "session_status_fade.h")
