"""Extract verbatim pinned bmagic templates and functions into one C compat oracle."""

from __future__ import annotations

import re
import subprocess
import sys

git = ["git", "--no-replace-objects", "-C", sys.argv[1]]
revision = sys.argv[2]


def pinned(path: str) -> str:
    return subprocess.check_output(
        [*git, "cat-file", "blob", f"{revision}:{path}"], text=True
    )


def extract_function(source: str, signature: str) -> str:
    start = source.find(signature)
    if start < 0:
        raise ValueError(f"missing {signature}")
    end = source.find("\n}", start)
    if end < 0:
        raise ValueError(f"incomplete {signature}")
    return source[start : end + 2]


def emit_shared(name: str, replacements: tuple[tuple[str, str], ...] = ()) -> None:
    text = pinned(f"src/overlays/bmagic/shared/{name}")
    # Expand nested shared .inc.c includes verbatim (e.g., BMagic_BuffSpikeOrbitBody.inc.c).
    text = re.sub(
        r'^#include "(overlays/bmagic/shared/[^"]+\.inc\.c)"\s*$',
        lambda m: pinned(f"src/{m[1]}"),
        text,
        flags=re.MULTILINE,
    )
    for old, new in replacements:
        if old not in text:
            raise ValueError(f"missing {old!r} in shared/{name}")
        text = text.replace(old, new)
    print(f"/* ---- verbatim shared/{name} ---- */")
    print(text)


def emit_overlay_fn(
    rel_path: str,
    signature: str,
    replacements: tuple[tuple[str, str], ...] = (),
) -> None:
    src = pinned(f"src/overlays/bmagic/{rel_path}")
    body = extract_function(src, signature)
    for old, new in replacements:
        if old not in body:
            raise ValueError(f"missing {old!r} in {rel_path}")
        body = body.replace(old, new)
    print(f"/* ---- verbatim {rel_path}: {signature} ---- */")
    print(body)


bmagic_h = pinned("src/overlays/bmagic/bmagic.h")
print("/* ---- verbatim bmagic.h inline helpers ---- */")
print(extract_function(bmagic_h, "static inline void BMagic_ResetLocalWork(void)"))
print(
    extract_function(bmagic_h, "static inline void BMagic_AdvanceEffectStep(u8 limit)")
)
print(
    extract_function(
        bmagic_h,
        "static inline void BMagic_DispatchTaskPair(Callback first, Callback second)",
    )
)

emit_shared(
    "BMagic_AllocEffect.inc.c",
    (("u32 BMagic_AllocEffect(", "u32 orig_BMagic_AllocEffect("),),
)
emit_shared(
    "Effect_SparkleAlloc.inc.c",
    (("u8 Effect_SparkleAlloc(", "u8 orig_Effect_SparkleAlloc("),),
)
emit_shared(
    "Effect_SparkleClear.inc.c",
    (("void Effect_SparkleClear(", "void orig_Effect_SparkleClear("),),
)
emit_shared("Actor_Clear.inc.c", (("void Actor_Clear(", "void orig_Actor_Clear("),))
emit_shared(
    "Effect_BrightenPalette.inc.c",
    (("void Effect_BrightenPalette(", "void orig_Effect_BrightenPalette("),),
)
emit_shared(
    "Effect_SparkleWaitFade.inc.c",
    (
        ("void Effect_SparkleWait(", "void orig_Effect_SparkleWait("),
        ("void Effect_FadePaletteOut(", "void orig_Effect_FadePaletteOut("),
    ),
)
emit_shared(
    "Effect_ReplacePaletteFade.inc.c",
    (("void Effect_ReplacePaletteFade(", "void orig_Effect_ReplacePaletteFade("),),
)
emit_shared(
    "Effect_PreparePalette.inc.c",
    (("void Effect_PreparePalette(", "void orig_Effect_PreparePalette("),),
)
emit_shared(
    "BMagic_SparkleUpdate.inc.c",
    (("void BMagic_SparkleUpdate(", "void orig_BMagic_SparkleUpdate("),),
)
emit_shared(
    "BMagic_SparkleInit.inc.c",
    (
        ("void BMagic_SparkleInit(", "void orig_BMagic_SparkleInit("),
        ("Effect_SparkleAlloc()", "orig_Effect_SparkleAlloc()"),
    ),
)
emit_shared(
    "BMagic_SparkleInitQueueSound.inc.c",
    (
        (
            "void BMagic_SparkleInitQueueSound(",
            "void orig_BMagic_SparkleInitQueueSound(",
        ),
        ("BMagic_AllocEffect()", "orig_BMagic_AllocEffect()"),
    ),
)
emit_shared(
    "Effect_DrawActor.inc.c",
    (("void Effect_DrawActor(", "void orig_Effect_DrawActor("),),
)
emit_shared(
    "BMagic_RingLife.inc.c",
    (
        ("void BMagic_RingExpand(", "void orig_BMagic_RingExpand("),
        ("void BMagic_RingEnd(", "void orig_BMagic_RingEnd("),
    ),
)
emit_overlay_fn(
    "magic055/03/ebonfire.c",
    "MATCH void BMagic_RingStart(void)",
    (("void BMagic_RingStart(", "void orig_ebonfire_RingStart("),),
)
emit_overlay_fn(
    "magic091/03/flare.c",
    "MATCH void BMagic_RingStart(void)",
    (("void BMagic_RingStart(", "void orig_flare_RingStart("),),
)
emit_shared(
    "BMagic_BuffSpikeSpin.inc.c",
    (("void BMagic_BuffSpikeSpin(", "void orig_BMagic_BuffSpikeSpin("),),
)
emit_shared(
    "BMagic_BuffSpikeOrbit.inc.c",
    (("void BMagic_BuffSpikeOrbit(", "void orig_BMagic_BuffSpikeOrbit("),),
)
emit_overlay_fn(
    "magic062/03/celerity.c",
    "MATCH void BMagic_CelerityStart(void)",
    (("void BMagic_CelerityStart(", "void orig_BMagic_CelerityStart("),),
)
emit_overlay_fn(
    "magic082/03/steroids.c",
    "MATCH void BMagic_SteroidsStart(void)",
    (("void BMagic_SteroidsStart(", "void orig_BMagic_SteroidsStart("),),
)
emit_overlay_fn(
    "magic167/03/last_resort.c",
    "MATCH void BMagic_LastResortStart(void)",
    (("void BMagic_LastResortStart(", "void orig_BMagic_LastResortStart("),),
)
print("#undef BMAGIC_EFFECT_SLOTS")
print("#undef BMAGIC_EFFECT_COUNT")
print("#define BMAGIC_EFFECT_SLOTS g_BMagicReviveEffects")
print("#define BMAGIC_EFFECT_COUNT 8")
emit_overlay_fn(
    "magic076/03/revive.c",
    "MATCH void BMagic_ReviveStart(void)",
    (("void BMagic_ReviveStart(", "void orig_BMagic_ReviveStart("),),
)
emit_overlay_fn(
    "magic076/03/revive.c",
    "MATCH static void BMagic_ReviveUpdate(void)",
    (("static void BMagic_ReviveUpdate(", "static void orig_BMagic_ReviveUpdate("),),
)
print("#undef BMAGIC_EFFECT_SLOTS")
print("#undef BMAGIC_EFFECT_COUNT")
print("#define BMAGIC_EFFECT_SLOTS g_BMagicSparkles")
print("#define BMAGIC_EFFECT_COUNT EFFECT_SPARKLE_COUNT")

print("/* ---- verbatim shared/BMagic_SpawnAtTargets.h ---- */")
print(pinned("src/overlays/bmagic/shared/BMagic_SpawnAtTargets.h"))
emit_shared(
    "Effect_StartOnZeroTick.inc.c",
    (("void Effect_StartOnZeroTick(", "void orig_Effect_StartOnZeroTick("),),
)
emit_shared(
    "Effect_CountDownAndPickRandom.inc.c",
    (
        (
            "void Effect_CountDownAndPickRandom(",
            "void orig_Effect_CountDownAndPickRandom(",
        ),
    ),
)
emit_shared(
    "Effect_ReleaseTarget.inc.c",
    (("void Effect_ReleaseTarget(", "void orig_Effect_ReleaseTarget("),),
)
emit_overlay_fn(
    "magic097/03/jolt.c",
    "MATCH static void BMagic_JoltStart(void)",
    (("static void BMagic_JoltStart(", "static void orig_BMagic_JoltStart("),),
)
emit_overlay_fn(
    "magic097/03/jolt.c",
    "MATCH static void BMagic_JoltBoltRise(void)",
    (("static void BMagic_JoltBoltRise(", "static void orig_BMagic_JoltBoltRise("),),
)
emit_overlay_fn(
    "magic098/03/lightning.c",
    "MATCH static void BMagic_LightningStart(void)",
    (
        (
            "static void BMagic_LightningStart(",
            "static void orig_BMagic_LightningStart(",
        ),
    ),
)
emit_overlay_fn(
    "magic098/03/lightning.c",
    "MATCH static void BMagic_LightningBoltRise(void)",
    (
        (
            "static void BMagic_LightningBoltRise(",
            "static void orig_BMagic_LightningBoltRise(",
        ),
    ),
)

print("/* ---- verbatim shared/Effect_SpawnTargetFades.inc.c ---- */")
print(pinned("src/overlays/bmagic/shared/Effect_SpawnTargetFades.inc.c"))
emit_overlay_fn(
    "magic073/03/vitalize.c",
    "MATCH static void BMagic_VitalizeSpawn(void)",
    (("static void BMagic_VitalizeSpawn(", "static void orig_BMagic_VitalizeSpawn("),),
)
emit_overlay_fn(
    "magic073/03/vitalize.c",
    "MATCH static void BMagic_VitalizeEnd(void)",
    (("static void BMagic_VitalizeEnd(", "static void orig_BMagic_VitalizeEnd("),),
)
emit_overlay_fn(
    "magic073/03/vitalize.c",
    "MATCH static void BMagic_VitalizeTask(void)",
    (
        ("static void BMagic_VitalizeTask(", "static void orig_BMagic_VitalizeTask("),
        ("BMagic_VitalizeSpawn", "orig_BMagic_VitalizeSpawn"),
        ("BMagic_VitalizeEnd", "orig_BMagic_VitalizeEnd"),
    ),
)
emit_overlay_fn(
    "magic074/03/vigor.c",
    "MATCH static void BMagic_VigorSpawn(void)",
    (("static void BMagic_VigorSpawn(", "static void orig_BMagic_VigorSpawn("),),
)
emit_overlay_fn(
    "magic074/03/vigor.c",
    "MATCH static void BMagic_VigorTask(void)",
    (
        ("static void BMagic_VigorTask(", "static void orig_BMagic_VigorTask("),
        ("BMagic_VigorSpawn", "orig_BMagic_VigorSpawn"),
        ("Effect_StartOnZeroTick", "orig_Effect_StartOnZeroTick"),
    ),
)
emit_overlay_fn(
    "magic120/03/whelp_breath.c",
    "MATCH void BMagic_WhelpBreathInit(void)",
    (("void BMagic_WhelpBreathInit(", "void orig_BMagic_WhelpBreathInit("),),
)
emit_overlay_fn(
    "magic120/03/whelp_breath.c",
    "MATCH void BMagic_WhelpBreathWaitGrown(void)",
    (("void BMagic_WhelpBreathWaitGrown(", "void orig_BMagic_WhelpBreathWaitGrown("),),
)
emit_overlay_fn(
    "magic120/03/whelp_breath.c",
    "MATCH static void BMagic_WhelpBreathStreamGrow(void)",
    (
        (
            "static void BMagic_WhelpBreathStreamGrow(",
            "static void orig_BMagic_WhelpBreathStreamGrow(",
        ),
    ),
)
