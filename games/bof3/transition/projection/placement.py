"""Field map-cell and placement tests."""

from . import Projection, bridge, remove_handlers

PROGRESS = "src/engine/state/progress"


def install(out: Projection) -> None:
    path = f"{PROGRESS}/game_placement_test.c"
    text = out.current(path)
    if "session_test_placement" in text or "placement.inc" in text:
        raise ValueError(f"placement test source is already projected in {path}")
    if text.count('#include "engine/game/00/game_00.h"') != 1:
        raise ValueError(f"unexpected placement test include in {path}")

    prototypes = (
        "static s32 Game_TestMapCellsWide(s32 pos_x, s32 pos_y, s32 wanted_code, s32 mask_cells);\n"
        "static u8  Game_TestMapCellsNarrow(s32 pos_x, s32 pos_y, u8 wanted_code, u8 mask_cells);\n"
        "static s32 Game_TestPlacementNarrow(s32 pos_x, s32 pos_y, s16 probe_range);\n"
        "static s32 Game_TestPlacementWide(s32 pos_x, s32 pos_y, s16 probe_range);\n"
    )
    if text.count(prototypes) != 1:
        raise ValueError(f"unexpected placement test prototypes in {path}")
    text = text.replace(prototypes, "")

    handlers = (
        "u8 Game_TestMapCells",
        "static u8 Game_TestMapCellsNarrow",
        "static s32 Game_TestMapCellsWide",
        "s32 Game_TestPlacement",
        "static bool Game_PlacementCellsBlocked",
        "static s32 Game_TestPlacementNarrow",
        "static s32 Game_TestPlacementWide",
    )
    for signature in handlers:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(
                f"unexpected placement test definition of {signature} in {path}"
            )
    text = remove_handlers(text, *handlers)
    if "MATCH " in text:
        raise ValueError(f"unhandled placement test provider in {path}")
    for name in (
        "Game_TestMapCellsNarrow",
        "Game_TestMapCellsWide",
        "Game_PlacementCellsBlocked",
        "Game_TestPlacementNarrow",
        "Game_TestPlacementWide",
        "Game_TestMapCells(",
        "Game_TestPlacement(",
    ):
        if name in text:
            raise ValueError(f"placement test provider remained in {path}: {name}")

    out.headers(PROGRESS, "session_placement.h")
    out.files[path] = text + "\n" + bridge("placement.inc")
