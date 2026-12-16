"""Route menu and scenario decisions to per-world systems in the private build snapshots."""

import re
import subprocess
import sys
from pathlib import Path


def source(repo: str, revision: str, path: str) -> str:
    return subprocess.check_output(
        ["git", "--no-replace-objects", "-C", repo, "show", f"{revision}:{path}"],
        text=True,
    )


def publish(path: Path, text: str) -> None:
    if not path.exists() or path.read_text() != text:
        path.write_text(text)


def title_frontend(text: str) -> str:
    """Keep the original yielding loader and both draw passes in the frontend."""
    table = re.compile(
        r"/\*[^/]*\*/\s*static Callback s_TitleStepHandlers\[8\] = \{[^}]+\};"
    )
    bridge = Path(__file__).with_name("title.inc").read_text()
    text, count = table.subn(lambda _: bridge, text)
    if count != 1:
        raise ValueError("unexpected title handler table")
    # The loader may yield. Publish the new state only when that call returns.
    substitutions = {
        "    SYS_ClearCurrentThread();": "    SYS_ClearCurrentThread();\n    session_title_reset();",
        """        Title_UpdateStartButton();
        s_TitleStepHandlers[g_SysThreads[1].tail.title_screen.state]();""": "        session_title_dispatch();",
        "    u16 state;\n": "",
        "    state                   = g_UITitleState;\n": "",
        "    g_UITitleState          = state + 1u;\n": "",
    }
    for old, new in substitutions.items():
        if text.count(old) != 1:
            raise ValueError(f"unexpected title frontend around {old.strip()}")
        text = text.replace(old, new)
    return text


def install(decomp: str, revision: str, enhanced: str, host_revision: str) -> None:
    game = Path(f"decomp-{revision}")
    host = Path(f"enhanced-{host_revision}")
    header = "src/console/bus/console.h"
    console = source(enhanced, host_revision, header)
    anchor = "struct Console\n{"
    if console.count(anchor) != 1:
        raise ValueError("unexpected console declaration")
    console = "namespace bof3 { struct SessionControls; }\n" + console.replace(
        anchor, anchor + "\n    const bof3::SessionControls* controls = nullptr;"
    )
    publish(host / header, console)

    # Read the pin every time. Never transform an already adapted source.
    files = subprocess.check_output(
        [
            "git",
            "--no-replace-objects",
            "-C",
            decomp,
            "grep",
            "-l",
            "-E",
            "g_InputRepeat(Delay|Buttons)",
            revision,
            "--",
            "src/*.c",
        ],
        text=True,
    )
    query = "src/engine/input/pad/input_repeated_buttons.c"
    frontend = "src/overlays/title/game/01/frontend.c"
    replacements = {frontend: title_frontend(source(decomp, revision, frontend))}
    menu = "src/overlays/menu/start/08"
    here = Path(__file__).parent
    replacements[f"{menu}/session_menu.h"] = (here / "session_menu.h").read_text()
    camp = f"{menu}/menu_camp.c"
    text = source(decomp, revision, camp)
    start = text.index("MATCH void Menu_CampChoiceScanCards(")
    end = text.index("MATCH void Menu_UpdateCamp(", start)
    replacements[camp] = (
        text[:start] + (here / "menu.inc").read_text() + "\n" + text[end:]
    )
    # The START overlay keeps one exit callback. Its decisions now come from the title choice.
    replacements[camp] += "\n" + (here / "menu_exit.inc").read_text()
    screen = f"{menu}/menu_camp_screen.c"
    text = source(decomp, revision, screen)
    start = text.index("MATCH static u8 Menu_RollSum(")
    end = text.index("MATCH s32 Menu_ScanSaveCards(", start)
    if (
        text[start:end].count("MATCH ") != 2
        or "Menu_RollPanelIcons(" not in text[start:end]
    ):
        raise ValueError("unexpected panel roll functions")
    replacements[screen] = text[:start] + text[end:]
    name = f"{menu}/menu_name_entry.c"
    text = source(decomp, revision, name)
    start = text.index("MATCH void Menu_NameEntryPick(")
    end = text.index("MATCH void Menu_NameEntryEnd(", start)
    text = text[:start] + (here / "picker.inc").read_text() + "\n" + text[end:]
    anchor = "    Party_InitDefaults();"
    if text.count(anchor) != 1:
        raise ValueError("unexpected name entry initializer")
    replacements[name] = '#include "session_menu.h"\n' + text.replace(
        anchor,
        anchor + "\n    session_name_reset(s_CampMenuState, CHARACTER_NAME_LENGTH);",
    )
    # Compile only the effect adapter beside the live room and quake tables.
    scenario = "src/overlays/scenario/scena00/00"
    frame = f"{scenario}/scene_frame.c"
    entry_header = (here / "session_entry.h").read_text()
    replacements[f"{menu}/session_entry.h"] = entry_header
    replacements[f"{scenario}/session_entry.h"] = entry_header
    text = source(decomp, revision, frame)
    start = text.index("MATCH static void Scene_ModeStart(void) {")
    end = text.index("\n}", start) + 2
    replacements[frame] = (
        text[:start]
        + (here / "first_area.inc").read_text()
        + text[end:]
        + "\n"
        + (here / "whelp.inc").read_text()
        + "\n"
        + (here / "mine_trigger.inc").read_text()
    )
    replacements[f"{scenario}/session_whelp.h"] = (here / "session_whelp.h").read_text()
    triggers = f"{scenario}/scenario_triggers.c"
    text = source(decomp, revision, triggers)
    start = text.index("MATCH s8 Scene_TestStepTrigger(")
    end = text.index("\n}", start) + 2
    # The bridge lives beside the dispatch table so it can validate the requested scene.
    replacements[triggers] = text[:start] + text[end:]
    config = f"{menu}/menu_config.c"
    text = source(decomp, revision, config)
    start = text.index("MATCH void Menu_ConfigChooseHeader(")
    end = text.index("MATCH void Menu_ConfigClose(", start)
    # Both the new game fade and the Camp slide finish by opening the same header.
    opening = text[:start]
    anchor = "        g_MenuPhaseState += 1;"
    if opening.count(anchor) != 2:
        raise ValueError("unexpected configuration menu initializer")
    opening = opening.replace(anchor, anchor + "\n        session_begin_config();")
    slide = text.index("MATCH void Menu_ConfigSlideOut(", end)
    if text[slide:].count("MATCH ") != 1:
        raise ValueError("unexpected configuration close handler")
    replacements[config] = (
        "static void session_begin_config(void);\n"
        + opening
        + (here / "config.inc").read_text()
        + "\n"
        + text[end:slide]
        + '#include "hooks/mods.h"\n'
        + (here / "new_game.inc").read_text()
    )
    for entry in files.splitlines():
        path = entry.split(":", 1)[1]
        text = source(decomp, revision, path)
        if path == query:
            signature = "MATCH s32 INPUT_GetRepeatedButtons(s32 button_mask) {"
            if text.count(signature) != 1 or text.count("MATCH ") != 1:
                raise ValueError("unexpected repeat implementation")
            text = (
                text.split(signature)[0]
                + """extern int session_repeat(unsigned held, unsigned pressed);
MATCH s32 INPUT_GetRepeatedButtons(s32 button_mask) {
    return session_repeat(g_PadStates[0].held, button_mask & HALF_MASK);
}
"""
            )
        else:
            text = re.sub(
                r"g_InputRepeatButtons\s*=\s*0u?;\s*g_InputRepeatDelay\s*=\s*0u?;",
                "session_repeat_reset(1);",
                text,
            )
            text = re.sub(
                r"g_InputRepeatButtons\s*=\s*0u?;", "session_repeat_reset(0);", text
            )
            if "g_InputRepeat" in text or "session_repeat_reset(" not in text:
                raise ValueError(f"unhandled repeat state access in {path}")
            text = "extern void session_repeat_reset(int clear_delay);\n" + text
        replacements[path] = text
    if query not in replacements:
        raise ValueError("repeat input source missing")
    for path, text in replacements.items():
        publish(game / path, text)


if __name__ == "__main__":
    install(*sys.argv[1:])
