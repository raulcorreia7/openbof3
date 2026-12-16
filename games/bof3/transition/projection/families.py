"""Project common overlay families into the private campaign build."""

from __future__ import annotations

import io
import re
import subprocess
import tarfile

from . import PARTY, Projection, bridge


def project_header(source: str) -> str:
    """Only retire complete units that define a single cached EMI word."""
    word = (
        r"(?:0[xX][a-fA-F0-9]+|[0-9]+|ETC_OVERLAY_[A-Z0-9_]+|AREA_MODULE_ID\([0-9]+\))"
    )
    match = re.fullmatch(
        r'\s*(#include "[\w./]+\.h")\s+(?:const\s+)?'
        r"((?:EMIModuleId\s+g_AreaModuleId|u32\s+g_(?:AreaModuleId|PlCharModuleId|SceneOverlayHeader)"
        r"|OverlayHeader\s+g_(?:EmiOverlayHeader|SceneOverlayHeader|BMagicModule))"
        rf"\s*=\s*(?:{word}|\{{\s*{word}\s*\}})\s*;)\s*",
        re.sub(r"/\*.*?\*/|//[^\n]*", " ", source, flags=re.DOTALL),
    )
    if not match:
        return source
    # The generator needs the declaration to bind the image on load. A const
    # declaration preserves that lookup without reserving a snapshot region.
    return f"/* EMI identifier only */\n{match[1]}\nconst {match[2]}\n"


def overlay_headers(out: Projection) -> None:
    # Native slot generation treats even an unused writable ID as snapshot state.
    # The disc supplies it in both the EMI table and the original payload.
    archive = subprocess.check_output(
        [
            "git",
            "--no-replace-objects",
            "-C",
            out.repo,
            "archive",
            out.revision,
            "--",
            "src/*/overlay_header.c",
        ]
    )
    with tarfile.open(fileobj=io.BytesIO(archive)) as files:
        for entry in files:
            if not entry.isfile() or entry.name in out.files:
                continue
            source = files.extractfile(entry).read().decode()
            # Republish retained sources so a reconfigure restores previously
            # omitted declarations when the selection rules change.
            out.files[entry.name] = project_header(source)


def plchar(out: Projection) -> None:
    """Replace personal action handlers at their two GAME entry points."""
    # The slot generator discovers writable dispatch tables by reading the
    # individual units. Drop those definitions before it emits snapshot spans.
    paths = out.git(
        "ls-tree", "-r", "--name-only", out.revision, "--", "src/overlays/plchar"
    )
    units = [
        path
        for path in paths.splitlines()
        if "/00/plchar" in path and path.endswith(".c")
    ]
    if len(units) != 143:
        raise ValueError(
            "review the changed personal action sources against the pinned oracle"
        )
    for path in units:
        out.files[path] = ""

    out.take_table(
        r"Callback g_PersonalActions\[PERSONAL_ACTION_COUNT\]\s*=\s*\{[^}]+\};",
        "personal action dispatch table",
    )
    out.take_table(
        r"Callback g_PersonalActionHandlers\[PERSONAL_ACTION_COUNT\]\s*=\s*\{[^}]+\};",
        "personal action route dispatch table",
    )

    out.headers(PARTY, "session_forage.h")
    leader = f"{PARTY}/party_leader.c"
    out.files[leader] += '\n#include "hooks/mods.h"\n' + bridge(
        "forage.inc", "families/plchar.inc"
    )

    # Party modes already share the leader translation unit.
    replacements = (
        (
            "src/engine/area/collision/area_climb_ladder.c",
            "g_PersonalActions[hint & 0x7F]();",
            "bof3_plchar_character_mode(hint & 0x7F);",
        ),
        (
            leader,
            "g_PersonalActionHandlers[g_SaveData.emi_loaded_character_index & EMI_LOADED_INDEX_MASK]();",
            "bof3_plchar_route_mode(g_SaveData.emi_loaded_character_index & EMI_LOADED_INDEX_MASK);",
        ),
    )
    for path, old, new in replacements:
        folder = path.rsplit("/", 1)[0]
        out.files[f"{folder}/plchar.h"] = bridge("families/plchar.h")
        text = out.files.get(path, out.source(path))
        if text.count(old) != 1:
            raise ValueError(f"unexpected plchar call site in {path}")
        out.files[path] = '#include "plchar.h"\n' + text.replace(old, new)


# The 15 pure-data simple boss overlays (zero .bss, zero custom attack/GPU code,
# and ID-only overlay_header.c files untouched by this projection).
BOSS_RETIRED_UNITS = (
    "src/overlays/boss/boss014/16/boss014_16.c",
    "src/overlays/boss/boss015/16/boss015_16.c",
    "src/overlays/boss/boss017/16/boss017_16.c",
    "src/overlays/boss/boss022/13/contest_garr.c",
    "src/overlays/boss/boss023/16/boss023_16.c",
    "src/overlays/boss/boss024/16/boss024_16.c",
    "src/overlays/boss/boss029/16/boss029_16.c",
    "src/overlays/boss/boss030/16/boss030_16.c",
    "src/overlays/boss/boss031/13/boss031_13.c",
    "src/overlays/boss/boss032/16/boss032_16.c",
    "src/overlays/boss/boss037/16/boss037_16.c",
    "src/overlays/boss/boss038/16/black_ship_ammonite.c",
    "src/overlays/boss/boss040/16/boss040_16.c",
    "src/overlays/boss/boss042/16/boss042_16.c",
    "src/overlays/boss/boss049/16/boss049_16.c",
)

_BOSS_MIGRATED_AI_INDICES = frozenset(
    {
        15,
        16,
        18,
        19,
        20,
        27,
        28,
        29,
        34,
        35,
        36,
        37,
        38,
        44,
        45,
        47,
        49,
        51,
        52,
        53,
        55,
        56,
        60,
    }
)

_BOSS_MIGRATED_ENCOUNTER_INDICES = frozenset(
    {
        14,
        15,
        17,
        22,
        23,
        24,
        29,
        30,
        31,
        32,
        37,
        38,
        40,
        42,
        44,
        45,
        46,
        48,
        49,
        53,
    }
)


def _replace_callback_table_entries(
    source: str, pattern: str, indices: frozenset[int], replacement: str, label: str
) -> str:
    match = re.search(pattern, source, flags=re.DOTALL)
    if match is None:
        raise ValueError(f"missing {label}")
    header, body, trailer = match.group(1), match.group(2), match.group(3)
    raw_entries = [item.strip() for item in body.split(",") if item.strip()]
    if max(indices) >= len(raw_entries):
        raise ValueError(f"{label} shorter than expected ({len(raw_entries)})")
    updated_entries = [
        replacement if idx in indices else entry
        for idx, entry in enumerate(raw_entries)
    ]
    rebuilt = header + "\n    " + ",\n    ".join(updated_entries) + ",\n" + trailer
    return source[: match.start()] + rebuilt + source[match.end() :]


def boss(out: Projection) -> None:
    """Retire only the 15 pure-data simple boss overlays while preserving native dispatch for custom bosses."""
    for unit in BOSS_RETIRED_UNITS:
        # Verify the unit exists in the pinned decomp before retiring it.
        out.source(unit)
        out.files[unit] = ""

    boss_h = bridge("families/boss.h")
    boss_inc = bridge("families/boss.inc")

    battle03 = "src/overlays/battle/battle/03"
    battle15 = "src/overlays/battle/battle/15"
    out.files[f"{battle03}/boss_bridge.h"] = boss_h
    out.files[f"{battle15}/boss_bridge.h"] = boss_h

    # 1. Replace ONLY the 24 migrated entries in g_BattleEnemyAIHandlers (leaving all 39 custom entries intact).
    battle_data_path = f"{battle03}/battle_data.c"
    battle_data = out.files.get(battle_data_path, out.source(battle_data_path))
    out.files[battle_data_path] = _replace_callback_table_entries(
        battle_data,
        r"((?:PORT\(const\)\s+)?Callback g_BattleEnemyAIHandlers\[BATTLE_ENEMY_AI_HANDLER_COUNT\]\s*=\s*\{)(.*?)(\};)",
        _BOSS_MIGRATED_AI_INDICES,
        "0",
        "g_BattleEnemyAIHandlers",
    )

    # Intercept migrated AI IDs at battle_enemy_ai.c; unmigrated custom IDs fall through to native slots.
    enemy_ai_path = f"{battle03}/battle_enemy_ai.c"
    enemy_ai = out.files.get(enemy_ai_path, out.source(enemy_ai_path))
    ai_call = "g_BattleEnemyAIHandlers[g_BattleCurrentEnemy->voice_bank_offset]();"
    if enemy_ai.count(ai_call) != 1:
        raise ValueError("unexpected enemy AI call site in battle_enemy_ai.c")
    ai_bridge = (
        '#include "boss_bridge.h"\n'
        "#define BOF3_BOSS_BRIDGE_AI\n" + boss_inc + "\n#undef BOF3_BOSS_BRIDGE_AI\n"
    )
    enemy_ai = enemy_ai.replace(
        '#include "battle_03.h"\n',
        '#include "battle_03.h"\n' + ai_bridge,
        1,
    )
    out.files[enemy_ai_path] = enemy_ai.replace(
        ai_call,
        "if (!bof3_boss_try_enemy_ai(g_BattleCurrentEnemy->voice_bank_offset)) {\n"
        "                " + ai_call + "\n"
        "            }",
    )

    # 2. Replace ONLY the 21 migrated entries in g_BattleLoadScriptedEncounterHandlers (leaving 0 and all 34 custom entries intact).
    setup_path = f"{battle15}/battle_enemy_setup.c"
    setup_src = out.files.get(setup_path, out.source(setup_path))
    setup_src = _replace_callback_table_entries(
        setup_src,
        r"((?:PORT\(const\)\s+)?Callback g_BattleLoadScriptedEncounterHandlers\[BATTLE_ENC_COUNT\]\s*=\s*\{)(.*?)(\};)",
        _BOSS_MIGRATED_ENCOUNTER_INDICES,
        "Battle_ScriptedEncounterNoOp",
        "g_BattleLoadScriptedEncounterHandlers",
    )
    enc_call = "g_BattleLoadScriptedEncounterHandlers[g_Battle.encounter]();"
    if setup_src.count(enc_call) != 1:
        raise ValueError(
            "unexpected scripted encounter call site in battle_enemy_setup.c"
        )
    enc_bridge = (
        '#include "menu/save_data.h"\n'
        '#include "boss_bridge.h"\n'
        "void Battle_CancelTurn(u8 battler_index);\n"
        "#define BOF3_BOSS_BRIDGE_ENCOUNTER\n"
        + boss_inc
        + "\n#undef BOF3_BOSS_BRIDGE_ENCOUNTER\n"
    )
    setup_src = setup_src.replace(
        '#include "battle_15.h"\n',
        '#include "battle_15.h"\n' + enc_bridge,
        1,
    )
    out.files[setup_path] = setup_src.replace(
        enc_call,
        "if (!bof3_boss_try_install_encounter(g_Battle.encounter)) {\n"
        "        " + enc_call + "\n"
        "    }",
    )
