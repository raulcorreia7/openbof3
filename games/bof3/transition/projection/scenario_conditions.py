"""Scenario, area, cell, leader and flag script conditions."""

import re

from . import Projection, bridge, remove_handlers

PROGRESS = "src/engine/state/progress"
TESTS = f"{PROGRESS}/game_scenario_tests.c"
AT_MOST = f"{PROGRESS}/game_is_scenario_at_most.c"
INCLUDE = '#include "engine/slus/slus.h"\n'

TESTS_HANDLERS = (
    "u8 Game_IsScenarioEqual",
    "u8 Game_IsAreaEqual",
    "u8 Game_TestSceneFlag",
    "u8 Game_IsScenarioStateEqual",
    "u8 Game_IsCellTypeEqual",
    "u8 Game_TestScenarioFlag",
    "u8 Game_IsLeaderEqual",
    "u8 Game_TestEventFlag",
)
AT_MOST_HANDLERS = ("u8 Game_IsScenarioAtMost",)


VARIABLE_HANDLERS = (
    "u8 Game_IsScriptVar0Equal",
    "u8 Game_IsScriptVar1Equal",
    "u8 Game_IsScriptVar2Equal",
    "u8 Game_IsScriptVar3Equal",
    "s32 Game_ScriptVarSet",
    "s32 Game_ScriptVarIsEqual",
    "s32 Game_ScriptVarInc",
    "s32 Game_TestNever",
)


VARIABLES = f"{PROGRESS}/game_script_vars.c"


def install(out: Projection) -> None:
    """One unit owns the progress predicates and bytecode adapters."""
    for path, handlers in (
        (TESTS, TESTS_HANDLERS),
        (AT_MOST, AT_MOST_HANDLERS),
        (VARIABLES, VARIABLE_HANDLERS),
    ):
        text = out.current(path)
        if text.count(INCLUDE) != 1 or text.count("MATCH ") != len(handlers):
            raise ValueError(f"{path}: unexpected scenario handlers")
        remaining = remove_handlers(text, *handlers)
        if (
            re.sub(r"/\*.*?\*/|//[^\n]*", "", remaining, flags=re.DOTALL).strip()
            != INCLUDE.strip()
        ):
            raise ValueError(f"{path}: unhandled scenario dependency")
        out.files[path] = ""
    out.headers(
        PROGRESS, "session_scenario_conditions.h", "session_scenario_variables.h"
    )
    out.files[TESTS] = INCLUDE + bridge(
        "scenario_conditions.inc", "scenario_variables.inc"
    )
