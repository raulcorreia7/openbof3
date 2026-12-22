"""Project common overlay families into the private campaign build."""

from __future__ import annotations

import io
import re
import subprocess
import tarfile
from pathlib import Path

from . import PARTY, Projection, bridge, replace_handler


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
    if out.live:
        root = Path(out.repo)
        for path in sorted((root / "src").rglob("overlay_header.c")):
            rel = path.relative_to(root).as_posix()
            if rel in out.files:
                continue
            out.files[rel] = project_header(path.read_text())
        return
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
    if out.live:
        root = Path(out.repo)
        units = [
            path.relative_to(root).as_posix()
            for path in sorted((root / "src/overlays/plchar").rglob("*.c"))
            if "/00/plchar" in path.relative_to(root).as_posix()
        ]
    else:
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
        text = out.current(path)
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
        3,
        6,
        7,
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
    battle_data = out.current(battle_data_path)
    out.files[battle_data_path] = _replace_callback_table_entries(
        battle_data,
        r"((?:PORT\(const\)\s+)?Callback g_BattleEnemyAIHandlers\[BATTLE_ENEMY_AI_HANDLER_COUNT\]\s*=\s*\{)(.*?)(\};)",
        _BOSS_MIGRATED_AI_INDICES,
        "0",
        "g_BattleEnemyAIHandlers",
    )

    # Intercept migrated AI IDs at battle_enemy_ai.c; unmigrated custom IDs fall through to native slots.
    enemy_ai_path = f"{battle03}/battle_enemy_ai.c"
    enemy_ai = out.current(enemy_ai_path)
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
    setup_src = out.current(setup_path)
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


# The 38 stateless Tier 1A+1B bmagic units (zero .bss moved, zero overlay_header.c edits;
# magic073/03/bmagic_alloc_effect.c stays in C pending upstream Vitalize OOB triage).
BMAGIC_RETIRED_UNITS = (
    # Tier 1A: pure slot allocators (14)
    "src/overlays/bmagic/magic070/03/effect_sparkle_alloc.c",
    "src/overlays/bmagic/magic071/03/effect_sparkle_alloc.c",
    "src/overlays/bmagic/magic072/03/effect_sparkle_alloc.c",
    "src/overlays/bmagic/magic074/03/bmagic_alloc_effect.c",
    "src/overlays/bmagic/magic076/03/bmagic_alloc_effect.c",
    "src/overlays/bmagic/magic083/03/bmagic_alloc_effect.c",
    "src/overlays/bmagic/magic092/03/bmagic_alloc_effect.c",
    "src/overlays/bmagic/magic144/03/bmagic_alloc_effect.c",
    "src/overlays/bmagic/magic146/03/bmagic_alloc_effect.c",
    "src/overlays/bmagic/magic158/03/bmagic_alloc_effect.c",
    "src/overlays/bmagic/magic162/03/bmagic_alloc_effect.c",
    "src/overlays/bmagic/magic166/03/bmagic_alloc_effect.c",
    "src/overlays/bmagic/magic168/03/bmagic_alloc_effect.c",
    "src/overlays/bmagic/magic169/03/bmagic_alloc_effect.c",
    # Tier 1A: pure sparkle palette fades (5)
    "src/overlays/bmagic/magic070/03/effect_sparkle_fade.c",
    "src/overlays/bmagic/magic071/03/effect_sparkle_fade.c",
    "src/overlays/bmagic/magic072/03/effect_sparkle_fade.c",
    "src/overlays/bmagic/magic162/03/effect_sparkle_fade.c",
    "src/overlays/bmagic/magic168/03/effect_sparkle_fade.c",
    # Tier 1A: pure buff spike orbit/spin (4)
    "src/overlays/bmagic/magic062/03/bmagic_buff_spike_orbit.c",
    "src/overlays/bmagic/magic062/03/bmagic_buff_spike_spin.c",
    "src/overlays/bmagic/magic082/03/bmagic_buff_spike_orbit.c",
    "src/overlays/bmagic/magic082/03/bmagic_buff_spike_spin.c",
    # Tier 1B: pure non-GPU spell mains (15)
    "src/overlays/bmagic/magic070/03/heal.c",
    "src/overlays/bmagic/magic071/03/rejuvenate.c",
    "src/overlays/bmagic/magic072/03/restore.c",
    "src/overlays/bmagic/magic162/03/transfer.c",
    "src/overlays/bmagic/magic168/03/cure.c",
    "src/overlays/bmagic/magic055/03/ebonfire.c",
    "src/overlays/bmagic/magic091/03/flare.c",
    "src/overlays/bmagic/magic097/03/jolt.c",
    "src/overlays/bmagic/magic098/03/lightning.c",
    "src/overlays/bmagic/magic062/03/celerity.c",
    "src/overlays/bmagic/magic082/03/steroids.c",
    "src/overlays/bmagic/magic167/03/last_resort.c",
    "src/overlays/bmagic/magic076/03/revive.c",
    "src/overlays/bmagic/magic073/03/vitalize.c",
    "src/overlays/bmagic/magic074/03/vigor.c",
)


def _attach_bmagic_bridge(
    out: Projection, host_path: str, flags: tuple[str, ...], body: str, inc_text: str
) -> None:
    src = out.current(host_path)
    defs = "".join(f"#define {flag}\n" for flag in flags)
    undefs = "".join(f"#undef {flag}\n" for flag in flags)
    out.files[host_path] = (
        src
        + '\n#include "overlays/bmagic/bmagic_bridge.h"\n'
        + defs
        + inc_text
        + "\n"
        + undefs
        + body
        + "\n"
    )


def bmagic(out: Projection) -> None:
    """Retire 38 stateless Tier 1A+1B bmagic units while keeping GPU draw units and C .bss in place."""
    for unit in BMAGIC_RETIRED_UNITS:
        out.source(unit)
        out.files[unit] = ""

    out.files["src/overlays/bmagic/bmagic_bridge.h"] = bridge("families/bmagic.h")
    inc = bridge("families/bmagic.inc")

    path = "src/overlays/bmagic/magic120/03/whelp_breath.c"
    text = out.current(path)
    for signature, action in (
        ("void BMagic_WhelpBreathInit", "init"),
        ("void BMagic_WhelpBreathWaitGrown", "wait"),
        ("static void BMagic_WhelpBreathStreamGrow", "grow"),
    ):
        body = f"MATCH {signature}(void) {{ bof3_bmagic_breath_{action}(); }}"
        if action == "init":
            body = (
                '#include "overlays/bmagic/bmagic_bridge.h"\n'
                f"#define BOF3_BMAGIC_BRIDGE_WHELP\n{inc}\n#undef BOF3_BMAGIC_BRIDGE_WHELP\n{body}"
            )
        text = replace_handler(text, signature, body)
    out.files[path] = text

    # Allocator-only overlays (7 overlays).
    alloc_only = (
        ("magic083", "shield.c", True),
        ("magic092", "fireblast.c", False),
        ("magic144", "wall_of_fire.c", False),
        ("magic146", "noting.c", True),
        ("magic158", "charm.c", False),
        ("magic166", "monopolize.c", False),
        ("magic169", "benediction.c", True),
    )
    for ov, host_file, has_actor_clear in alloc_only:
        body = (
            "u32 BMagic_AllocEffect(void) {\n"
            "    return bof3_bmagic_alloc_slot(&BMAGIC_EFFECT_SLOTS[0].header.flags, "
            "sizeof(BMAGIC_EFFECT_SLOTS[0]), BMAGIC_EFFECT_COUNT, 1u);\n"
            "}\n"
        )
        if has_actor_clear:
            body += "void Actor_Clear(void) { bof3_bmagic_clear_local_work(); }\n"
        _attach_bmagic_bridge(
            out,
            f"src/overlays/bmagic/{ov}/03/{host_file}",
            ("BOF3_BMAGIC_BRIDGE_ALLOC",),
            body,
            inc,
        )

    # Sparkle overlays (5 overlays: magic070/071/072 + magic162/168).
    for ov, use_queue_sound in (
        ("magic070", False),
        ("magic071", False),
        ("magic072", False),
        ("magic162", True),
        ("magic168", True),
    ):
        if use_queue_sound:
            alloc_fn = (
                "u32 BMagic_AllocEffect(void) {\n"
                "    return bof3_bmagic_alloc_slot(&BMAGIC_EFFECT_SLOTS[0].header.flags, "
                "sizeof(BMAGIC_EFFECT_SLOTS[0]), BMAGIC_EFFECT_COUNT, 1u);\n"
                "}\n"
            )
            init_fn = (
                "void BMagic_SparkleInitQueueSound(void) {\n"
                "    bof3_bmagic_sparkle_init(g_BMagicSparkles, EFFECT_SPARKLE_COUNT, EFFECT_SPARKLE_TYPE, "
                "g_BMagicSparkleCounts, g_BMagicSparkleDelays, 1);\n"
                "}\n"
            )
        else:
            alloc_fn = (
                "u8 Effect_SparkleAlloc(void) {\n"
                "    return (u8)bof3_bmagic_alloc_slot(&g_BMagicSparkles[0].header.flags, "
                "sizeof(g_BMagicSparkles[0]), EFFECT_SPARKLE_COUNT, EFFECT_SPARKLE_IN_USE);\n"
                "}\n"
            )
            init_fn = (
                "void BMagic_SparkleInit(void) {\n"
                "    bof3_bmagic_sparkle_init(g_BMagicSparkles, EFFECT_SPARKLE_COUNT, EFFECT_SPARKLE_TYPE, "
                "g_BMagicSparkleCounts, g_BMagicSparkleDelays, 0);\n"
                "}\n"
            )
        body = (
            alloc_fn
            + "void Effect_SparkleClear(void) { bof3_bmagic_clear_sparkle(g_BMagicSparkle); }\n"
            + "void Effect_BrightenPalette(void) { bof3_bmagic_brighten_palette(); }\n"
            + "void Effect_SparkleWait(void) { bof3_bmagic_sparkle_wait(); }\n"
            + "void Effect_FadePaletteOut(void) { bof3_bmagic_fade_palette_out(); }\n"
            + "void Effect_ReplacePaletteFade(void) { bof3_bmagic_replace_palette_fade(); }\n"
            + "void BMagic_SparkleUpdate(void) {\n"
            + "    bof3_bmagic_sparkle_update(g_BMagicSparkles, EFFECT_SPARKLE_COUNT, &g_BMagicSparkle, "
            + "g_BMagicSparkleModeHandlers.steps, Effect_SparkleUpdateMode);\n"
            + "}\n"
            + init_fn
        )
        _attach_bmagic_bridge(
            out,
            f"src/overlays/bmagic/{ov}/03/effect_sparkle.c",
            (
                "BOF3_BMAGIC_BRIDGE_ALLOC",
                "BOF3_BMAGIC_BRIDGE_FADE",
                "BOF3_BMAGIC_BRIDGE_SPARKLE",
            ),
            body,
            inc,
        )

    # Ring-life overlays (magic055 Ebonfire, magic091 Flare).
    for ov, spell_const in (
        ("magic055", "BMAGIC_RING_EBONFIRE"),
        ("magic091", "BMAGIC_RING_FLARE"),
    ):
        body = (
            "void Effect_DrawActor(void) {\n"
            "    bof3_bmagic_ring_draw_actor(g_BMagicRingModeHandlers.steps, "
            "BMagic_RingDrawDisc, Effect_SetActorMatrix, BMagic_RingDrawShade);\n"
            "}\n"
            f"void BMagic_RingStart(void) {{ bof3_bmagic_ring_start({spell_const}); }}\n"
            f"void BMagic_RingExpand(void) {{ bof3_bmagic_ring_expand({spell_const}); }}\n"
            "void BMagic_RingEnd(void) { bof3_bmagic_ring_end(); }\n"
        )
        _attach_bmagic_bridge(
            out,
            f"src/overlays/bmagic/{ov}/03/bmagic_ring_band.c",
            ("BOF3_BMAGIC_BRIDGE_RING",),
            body,
            inc,
        )

    # Buff overlays: magic062 Celerity, magic082 Steroids, magic167 Last Resort, magic076 Revive.
    _attach_bmagic_bridge(
        out,
        "src/overlays/bmagic/magic062/03/effect_brighten_palette.c",
        (
            "BOF3_BMAGIC_BRIDGE_FADE",
            "BOF3_BMAGIC_BRIDGE_BUFF",
            "BOF3_BMAGIC_BRIDGE_SPIKE",
        ),
        (
            "void Effect_DispatchMode(void) { g_BMagicOverlayModeHandlers.steps[SELF(PartyMember)->header.mode](); }\n"
            "void BMagic_CelerityStart(void) { bof3_bmagic_buff_start(BMAGIC_BUFF_CELERITY, 0u, 0, 0u); }\n"
            "void Effect_ReplacePaletteFade(void) { bof3_bmagic_replace_palette_fade(); }\n"
            "void BMagic_BuffSpikeSpin(void) { bof3_bmagic_buff_spike_spin(BMagic_BuffSpikeDrawGlow, BMagic_BuffSpikeDraw); }\n"
            "void BMagic_BuffSpikeOrbit(void) { bof3_bmagic_buff_spike_orbit(BMagic_BuffSpikeDrawGlow, BMagic_BuffSpikeDraw, Effect_Reset); }\n"
        ),
        inc,
    )
    _attach_bmagic_bridge(
        out,
        "src/overlays/bmagic/magic082/03/effect_brighten_palette.c",
        (
            "BOF3_BMAGIC_BRIDGE_FADE",
            "BOF3_BMAGIC_BRIDGE_BUFF",
            "BOF3_BMAGIC_BRIDGE_SPIKE",
        ),
        (
            "void Effect_DispatchMode(void) { g_BMagicOverlayModeHandlers.steps[SELF(PartyMember)->header.mode](); }\n"
            "void BMagic_SteroidsStart(void) {\n"
            "    bof3_bmagic_buff_start(BMAGIC_BUFF_STEROIDS, (u8)BMagic_StatBuffSelectAbility(), 0, 0u);\n"
            "}\n"
            "void Effect_ReplacePaletteFade(void) { bof3_bmagic_replace_palette_fade(); }\n"
            "void BMagic_BuffSpikeSpin(void) { bof3_bmagic_buff_spike_spin(BMagic_BuffSpikeDrawGlow, BMagic_BuffSpikeDraw); }\n"
            "void BMagic_BuffSpikeOrbit(void) { bof3_bmagic_buff_spike_orbit(BMagic_BuffSpikeDrawGlow, BMagic_BuffSpikeDraw, Effect_Reset); }\n"
        ),
        inc,
    )
    _attach_bmagic_bridge(
        out,
        "src/overlays/bmagic/magic167/03/effect_brighten_palette.c",
        ("BOF3_BMAGIC_BRIDGE_FADE", "BOF3_BMAGIC_BRIDGE_BUFF"),
        (
            "void Effect_DispatchMode(void) { g_BMagicOverlayModeHandlers.steps[SELF(PartyMember)->header.mode](); }\n"
            "void BMagic_LastResortStart(void) { bof3_bmagic_buff_start(BMAGIC_BUFF_LAST_RESORT, 0u, 0, 0u); }\n"
            "void Effect_PreparePalette(void) { bof3_bmagic_replace_palette_fade(); }\n"
        ),
        inc,
    )
    _attach_bmagic_bridge(
        out,
        "src/overlays/bmagic/magic076/03/effect_brighten_palette.c",
        (
            "BOF3_BMAGIC_BRIDGE_ALLOC",
            "BOF3_BMAGIC_BRIDGE_FADE",
            "BOF3_BMAGIC_BRIDGE_BUFF",
        ),
        (
            "u32 BMagic_AllocEffect(void) {\n"
            "    return bof3_bmagic_alloc_slot(&BMAGIC_EFFECT_SLOTS[0].header.flags, "
            "sizeof(BMAGIC_EFFECT_SLOTS[0]), BMAGIC_EFFECT_COUNT, 1u);\n"
            "}\n"
            "void Actor_Clear(void) { bof3_bmagic_clear_local_work(); }\n"
            "static void BMagic_ReviveUpdate(void) {\n"
            "    bof3_bmagic_revive_update(BMAGIC_EFFECT_SLOTS, BMAGIC_EFFECT_COUNT, "
            "g_BMagicReviveModeHandlers.steps, BMagic_ReviveSlotUpdate);\n"
            "}\n"
            "void BMagic_ReviveStart(void) {\n"
            "    bof3_bmagic_buff_start(BMAGIC_BUFF_REVIVE, BMagic_ActionIsNotRaiseDead(), "
            "BMAGIC_EFFECT_SLOTS, BMAGIC_EFFECT_COUNT);\n"
            "}\n"
            "void Effect_PreparePalette(void) { bof3_bmagic_replace_palette_fade(); }\n"
        ),
        inc,
    )

    # Bolt overlays: magic097 Jolt and magic098 Lightning (with param.timer += 1 release fix).
    _attach_bmagic_bridge(
        out,
        "src/overlays/bmagic/magic097/03/bmagic_jolt_bolt.c",
        ("BOF3_BMAGIC_BRIDGE_BOLT",),
        (
            "void Effect_StartOnZeroTick(void) { bof3_bmagic_start_on_zero_tick(); }\n"
            "void Effect_CountDownAndPickRandom(void) { bof3_bmagic_countdown_pick_random(); }\n"
            "void Effect_ReleaseTarget(void) { bof3_bmagic_release_target(); }\n"
            "static void BMagic_JoltBoltRise(void) { bof3_bmagic_bolt_rise(); }\n"
            "static void BMagic_JoltBoltUpdate(void) {\n"
            "    switch (SELF(PartyMember)->header.step) {\n"
            "    case 0: Effect_CountDownAndPickRandom(); break;\n"
            "    case 1: BMagic_JoltBoltRise(); break;\n"
            "    case 2: Effect_ReleaseTarget(); break;\n"
            "    case 3: Effect_CountDownByTwoAndEnd(); break;\n"
            "    default: break;\n"
            "    }\n"
            "    Battle_ProjectRange();\n"
            "    if (SELF(PartyMember)->header.step != 0 && SELF(PartyMember)->header.flags != 0) {\n"
            "        Effect_SetActorMatrixRolled();\n"
            "        BMagic_JoltBoltDrawBand(MAGIC097_BAND_HEIGHT, 32, 0x7);\n"
            "        SELF(PartyMember)->param.timer += 4;\n"
            "        BMagic_JoltBoltDrawBand(MAGIC097_BAND_HEIGHT, 64, 0xF);\n"
            "        Effect_DrawBolt();\n"
            "        SELF(PartyMember)->param.timer += 4;\n"
            "        BMagic_JoltBoltDrawBand(MAGIC097_BAND_HEIGHT, 96, 0x1F);\n"
            "        Effect_DrawBolt();\n"
            "        SELF(PartyMember)->param.timer -= 8;\n"
            "        SELF(PartyMember)->screen_x.value += 16;\n"
            "        BMagic_JoltBoltDrawFlash();\n"
            "        SELF(PartyMember)->screen_x.value -= 32;\n"
            "        BMagic_JoltBoltDrawFlash();\n"
            "        PopMatrix();\n"
            "    }\n"
            "}\n"
            "static void BMagic_DispatchEffectMode(void) {\n"
            "    switch (SELF(PartyMember)->header.mode) {\n"
            "    case 0: BMagic_JoltBoltUpdate(); break;\n"
            "    case 1: Effect_CountDownAndPickRandom(); break;\n"
            "    case 2: BMagic_JoltBoltRise(); break;\n"
            "    case 3: Effect_ReleaseTarget(); break;\n"
            "    case 4: Effect_CountDownByTwoAndEnd(); break;\n"
            "    default: break;\n"
            "    }\n"
            "}\n"
            "static void BMagic_JoltTask(void) {\n"
            "    if (SELF(PartyMember)->header.mode == 0u) {\n"
            "        bof3_bmagic_bolt_start(BMAGIC_BOLT_JOLT);\n"
            "    } else if (SELF(PartyMember)->header.mode == 1u) {\n"
            "        Effect_StartOnZeroTick();\n"
            "    }\n"
            "}\n"
        ),
        inc,
    )
    _attach_bmagic_bridge(
        out,
        "src/overlays/bmagic/magic098/03/bmagic_lightning.c",
        ("BOF3_BMAGIC_BRIDGE_BOLT",),
        (
            "void Effect_StartOnZeroTick(void) { bof3_bmagic_start_on_zero_tick(); }\n"
            "void Effect_CountDownAndPickRandom(void) { bof3_bmagic_countdown_pick_random(); }\n"
            "void Effect_ReleaseTarget(void) { bof3_bmagic_release_target(); }\n"
            "static void BMagic_LightningBoltRise(void) { bof3_bmagic_bolt_rise(); }\n"
            "static void BMagic_LightningBoltUpdate(void) {\n"
            "    switch (SELF(PartyMember)->header.step) {\n"
            "    case 0: Effect_CountDownAndPickRandom(); break;\n"
            "    case 1: BMagic_LightningBoltRise(); break;\n"
            "    case 2: Effect_ReleaseTarget(); break;\n"
            "    case 3: Effect_CountDownByTwoAndEnd(); break;\n"
            "    default: break;\n"
            "    }\n"
            "    Battle_ProjectRange();\n"
            "    if (SELF(PartyMember)->header.step != 0 && SELF(PartyMember)->header.flags != 0) {\n"
            "        Effect_SetActorMatrixRolled();\n"
            "        BMagic_LightningBoltDrawBand(24, 32, 3);\n"
            "        SELF(PartyMember)->param.timer += 8;\n"
            "        BMagic_LightningBoltDrawBand(16, 80, 0xF);\n"
            "        SELF(PartyMember)->param.timer += 2;\n"
            "        BMagic_LightningBoltDrawArcs();\n"
            "        SELF(PartyMember)->param.timer += 6;\n"
            "        BMagic_LightningBoltDrawBand(16, 128, 0x1F);\n"
            "        SELF(PartyMember)->param.timer -= 16;\n"
            "        SELF(PartyMember)->screen_x.value += 24;\n"
            "        BMagic_LightningBoltDrawFlash();\n"
            "        SELF(PartyMember)->screen_x.value -= 48;\n"
            "        BMagic_LightningBoltDrawFlash();\n"
            "        PopMatrix();\n"
            "    }\n"
            "}\n"
            "static void BMagic_DispatchEffectMode(void) {\n"
            "    switch (SELF(PartyMember)->header.mode) {\n"
            "    case 0: BMagic_LightningBoltUpdate(); break;\n"
            "    case 1: Effect_CountDownAndPickRandom(); break;\n"
            "    case 2: BMagic_LightningBoltRise(); break;\n"
            "    case 3: Effect_ReleaseTarget(); break;\n"
            "    case 4: Effect_CountDownByTwoAndEnd(); break;\n"
            "    default: break;\n"
            "    }\n"
            "}\n"
            "static void BMagic_LightningTask(void) {\n"
            "    if (SELF(PartyMember)->header.mode == 0u) {\n"
            "        bof3_bmagic_bolt_start(BMAGIC_BOLT_LIGHTNING);\n"
            "    } else if (SELF(PartyMember)->header.mode == 1u) {\n"
            "        Effect_StartOnZeroTick();\n"
            "    }\n"
            "}\n"
        ),
        inc,
    )

    # Group heal overlays: magic073 Vitalize (calling untouched C BMagic_VitalizeCountBusy) and magic074 Vigor.
    _attach_bmagic_bridge(
        out,
        "src/overlays/bmagic/magic073/03/bmagic_vitalize_actor.c",
        ("BOF3_BMAGIC_BRIDGE_GROUP_HEAL",),
        (
            "static void BMagic_VitalizeTask(void) {\n"
            "    bof3_bmagic_group_heal_task(BMAGIC_GROUP_HEAL_VITALIZE, BMAGIC_EFFECT_SLOTS, "
            "BMAGIC_EFFECT_COUNT, &g_BMagicVitalizeSparkle, BMagic_VitalizeSlotUpdate, BMagic_VitalizeCountBusy);\n"
            "}\n"
            "static void BMagic_DispatchEffectMode(void) {\n"
            "    g_BMagicEffectModeHandlers[SELF(PartyMember)->header.mode]();\n"
            "}\n"
            "void BMagic_VitalizeRunStep(void) {\n"
            "    g_BMagicVitalizeRunStepHandlers.steps[SELF(PartyMember)->header.step]();\n"
            "}\n"
        ),
        inc,
    )
    _attach_bmagic_bridge(
        out,
        "src/overlays/bmagic/magic074/03/bmagic_vigor_actor.c",
        ("BOF3_BMAGIC_BRIDGE_ALLOC", "BOF3_BMAGIC_BRIDGE_GROUP_HEAL"),
        (
            "u32 BMagic_AllocEffect(void) {\n"
            "    return bof3_bmagic_alloc_slot(&BMAGIC_EFFECT_SLOTS[0].header.flags, "
            "sizeof(BMAGIC_EFFECT_SLOTS[0]), BMAGIC_EFFECT_COUNT, 1u);\n"
            "}\n"
            "void BMagic_VigorEffectClear(void) { bof3_bmagic_clear_sparkle(g_BMagicVigorSparkle); }\n"
            "void Effect_StartOnZeroTick(void) { bof3_bmagic_group_heal_end(0); }\n"
            "static void BMagic_VigorTask(void) {\n"
            "    bof3_bmagic_group_heal_task(BMAGIC_GROUP_HEAL_VIGOR, BMAGIC_EFFECT_SLOTS, "
            "BMAGIC_EFFECT_COUNT, &g_BMagicVigorSparkle, BMagic_VigorSlotUpdate, 0);\n"
            "}\n"
            "static void BMagic_DispatchEffectMode(void) {\n"
            "    g_BMagicEffectModeHandlers[SELF(PartyMember)->header.mode]();\n"
            "}\n"
            "void BMagic_VigorRunStep(void) {\n"
            "    g_BMagicVigorRunStepHandlers.steps[SELF(PartyMember)->header.step]();\n"
            "}\n"
        ),
        inc,
    )
