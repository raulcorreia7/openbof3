"""Character progression limits and level-up/stat cap checks."""

from . import Projection, bridge, remove_handlers

CHARACTER = "src/engine/party/character"
BATTLE = "src/overlays/battle/battle"


def _current(out: Projection, path: str) -> str:
    return out.files[path] if path in out.files else out.source(path)


def _remove(text: str, path: str, signatures: tuple[str, ...], marker: str) -> str:
    if marker in text:
        raise ValueError(f"progression already projected in {path}")
    for signature in signatures:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(f"unexpected progression handlers in {path}: {signature}")
    text = remove_handlers(text, *signatures)
    if marker in text:
        raise ValueError(f"progression marker remained in {path}")
    return text


def _attach(
    out: Projection,
    path: str,
    folder: str,
    signatures: tuple[str, ...],
    flag: str,
    inc: str,
) -> None:
    text = _current(out, path)
    text = _remove(text, path, signatures, "session_progression.h")
    guard = f"/* {flag} */\n#define {flag} 1\n{inc}\n#undef {flag}\n"
    out.files[path] = text.rstrip() + "\n\n" + guard
    out.headers(folder, "session_progression.h")


def install(out: Projection) -> None:
    inc = bridge("progression.inc")
    _attach(
        out,
        f"{CHARACTER}/char_stats_add.c",
        CHARACTER,
        ("s32 Char_AddCappedStat", "s16 Char_AddStat"),
        "PROGRESSION_CHAR_STATS",
        inc,
    )
    level = f"{CHARACTER}/char_apply_level_ups.c"
    text = _current(out, level)
    for required in (
        "HOOK_FUNC_VOID(HOOK_FUNC_CHAR_APPLY_LEVEL_UPS, char_id);",
        "HOOK_CAP(level, LEVEL_GROWTH_LEVEL_COUNT)",
        "Char_RebuildStats(&g_SaveData.characters[(u8)char_id]);",
    ):
        if required not in text:
            raise ValueError(f"unexpected level-up boundary in {level}: {required}")
    _attach(
        out,
        level,
        CHARACTER,
        ("void Char_ApplyLevelUps",),
        "PROGRESSION_CHAR_LEVEL_UPS",
        inc,
    )
    _attach(
        out,
        f"{BATTLE}/03/battle_slot_state.c",
        f"{BATTLE}/03",
        ("s16 Battle_ScaleStat",),
        "PROGRESSION_BATTLE_SCALE",
        inc,
    )
    _attach(
        out,
        f"{BATTLE}/15/battle_enemy_event_effects.c",
        f"{BATTLE}/15",
        ("static void Battle_ScaleEnemyStat",),
        "PROGRESSION_ENEMY_SCALE",
        inc,
    )
