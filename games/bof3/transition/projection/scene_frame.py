"""Replace scene storage and its aliases, while keeping C lvalues stable across yields."""

from . import Projection


def install(out: Projection) -> None:
    def replace(path: str, original: str, replacement: str) -> None:
        source = out.current(path)
        if source.count(original) != 1:
            raise ValueError(f"{path}: unexpected scene storage declaration")
        out.files[path] = source.replace(original, replacement)

    cursor = "include/scenario/state.h"
    text = out.current(cursor)
    start = text.index("typedef struct ScenarioState {")
    end = text.index("} ScenarioState;", start) + len("} ScenarioState;")
    replace(cursor, text[start:end], '#include "session_scene_frame.h"')
    replace(
        cursor,
        "extern ScenarioState g_ScenarioState; /* 0x80146870 */",
        "#define g_ScenarioState (session_scene_frame()->cursor)",
    )
    replace(
        "include/game/script.h",
        "extern u8 g_ScriptVars[SCRIPT_VAR_COUNT];",
        '#include "session_scene_frame.h"\n'
        "#define g_ScriptVars (session_scene_frame()->variables.bytes)\n"
        "typedef char SessionScriptCountCheck[sizeof(g_ScriptVars) == SCRIPT_VAR_COUNT ? 1 : -1];",
    )
    for menu in ("shisu", "bate"):
        replace(
            f"src/overlays/menu/{menu}/00/{menu}_00.h",
            "#define g_ScenarioState (*(struct ScenarioState*)&g_ScenarioState)",
            '#include "scenario/state.h"',
        )
    out.headers("include", "session_scene_frame.h")
    out.drop_resident(
        "g_ScriptVars",
        "g_ScriptVarsWord",
        "g_ScriptVar1",
        "g_ScriptVar2",
        "g_ScriptVar3",
        "g_ScenarioState",
        "g_ScenarioFlags",
        "g_ScenarioMode",
        "g_ScenarioStagedActorSlot",
        "g_ScenarioTimer",
    )
