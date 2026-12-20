"""Block actor collision, path probe and push responses."""

import re

from . import DATA, Projection, bridge, remove_handlers

BLOCK = "src/engine/actor/task/actor_block.c"


def install(out: Projection) -> None:
    text = out.files[BLOCK] if BLOCK in out.files else out.source(BLOCK)
    handlers = (
        "void Actor_BlockUpdate",
        "void Actor_BlockStart",
        "void Actor_BlockWait",
        "void Actor_BlockSlide",
        "void Actor_BlockShatter",
        "static bool Actor_BlockIsPathBlocked",
        "static s32 Actor_BlockIsCellSolid",
        "static void Actor_BlockClaimCells",
        "static void Actor_BlockReleaseCells",
    )
    text = remove_handlers(text, *handlers)
    if "MATCH " in text:
        raise ValueError("unhandled block provider in actor_block.c")
    if (
        "typedef struct BlockSavedCells" not in text
        or "ASSERT_SIZE(BlockSavedCells, 0x18);" not in text
    ):
        raise ValueError("unexpected block saved cell layout")
    if DATA not in out.files:
        out.files[DATA] = out.source(DATA)
    table = out.take_table(
        r"Callback g_ActorBlockModeHandlers\[ACTOR_BLOCK_MODE_COUNT\]\s*=\s*([^;]+);",
        "actor block dispatch",
    )
    if re.findall(r"Actor_Block(\w+)", table) != ["Start", "Wait", "Slide", "Shatter"]:
        raise ValueError("unexpected actor block dispatch order")
    out.files[BLOCK] = text + "\n" + bridge("block_motion.inc")
    out.headers("src/engine/actor/task", "session_block_motion.h")
