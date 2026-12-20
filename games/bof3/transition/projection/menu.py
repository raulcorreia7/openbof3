"""Title, trade, camp, card and repeated button controls."""

import re

from . import (
    MENU,
    Projection,
    bridge,
    remove_handlers,
    replace_handler,
)

SHOP = "src/overlays/menu/shop/00"


def fairy_report(out: Projection) -> None:
    """The eight-byte text copy spans five-byte names and the save block's trailing padding."""
    path = "src/overlays/commu/commu05/07/fairy_group_lists.c"
    text = out.source(path)
    for old, new in (
        ("u8(*names)[5];", "const u8* names;"),
        (
            "names = g_FairySavedNames;",
            "names = (const u8*)&g_SaveData + offsetof(SaveData, fairy_saved_names);",
        ),
        (
            "names[g_FairyVillageUpdates[i].fairy][k]",
            "g_FairyVillageUpdates[i].fairy < FAIRY_JOB_COUNT ? names[g_FairyVillageUpdates[i].fairy * FAIRY_NAME_LENGTH + k] : 0",
        ),
    ):
        if text.count(old) != 1:
            raise ValueError(f"unexpected fairy report around {old}")
        text = text.replace(old, new)
    out.files[path] = "#include <stddef.h>\n" + text


def title_frontend(text: str) -> str:
    """Keep the original yielding loader and both draw passes in the frontend."""
    table = re.compile(
        r"/\*[^/]*\*/\s*static (?:PORT\(const\)\s+)?Callback s_TitleStepHandlers\[TITLE_STEP_COUNT\] = \{[^}]+\};"
    )
    title = bridge("title.inc")
    text, count = table.subn(lambda _: title, text)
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
        "    g_UITitleFadePhase      = 1u;\n": "",
        "    g_UITitleBannerScroll   = 200u;\n": "",
        "    g_UITitleBannerAlpha    = 0u;\n": "",
        "    g_UITitleChoicePhase    = 0u;\n": "",
        "    g_UITitlePrimaryAlpha   = 0u;\n": "",
        "    g_UITitleSecondaryAlpha = 0u;\n": "",
    }
    for old, new in substitutions.items():
        if text.count(old) != 1:
            raise ValueError(f"unexpected title frontend around {old.strip()}")
        text = text.replace(old, new)
    return text


def title(out: Projection) -> None:
    frontend = "src/overlays/title/game/01/frontend.c"
    out.files[frontend] = title_frontend(out.source(frontend))
    draw = "src/overlays/title/game/01/title_draw.c"
    text = replace_handler(out.source(draw), "void Title_UpdateBannerFade")
    # The packed popup request aliases both fade bytes. The marker must use
    # their world-owned state, just like Start and the window draw pass.
    panels = "Title_DrawChoicePanels(u8 selected, u8 alpha)"
    marker = "    if ((g_SysThreads[1].tail.title_screen.popup.request & WIN_POPUP_PENDING_MASK) == WIN_POPUP_PENDING_OPEN) {"
    if text.count(panels) != 1 or text.count(marker) != 1:
        raise ValueError("unexpected title marker")
    text = text.replace(
        panels, "Title_DrawChoicePanels(u8 selected, u8 alpha, int pulse)"
    )
    text = text.replace("    s32 pulse;\n    s32 pulse_counter;\n", "")
    start = text.index(marker)
    end = text.index("\n}", start)
    text = (
        text[:start]
        + """    if (pulse >= 0) {
        prim = Title_BuildGlyphPrim(48, 184, 7, 2, 0);
        setRGB0((SPRT*)prim, pulse, pulse, pulse);
    }"""
        + text[end:]
    )
    out.files[draw] = replace_handler(
        text, "void Title_UpdateWindowFade", bridge("title_draw.inc")
    )
    out.headers("src/overlays/title/game/01", "session_title.h")


def trade(out: Projection) -> None:
    items = "src/engine/party/item"
    record = f"{items}/item_record.c"
    out.files[record] = (
        out.source(record)
        + '\n#include "hooks/mods.h"\n#include "platform/item.h"\n'
        + bridge("inventory.inc", "wallet.inc")
    )
    out.headers(items, "session_inventory.h")
    characters = "src/engine/party/character"
    abilities = f"{characters}/char_abilities.c"
    out.files[abilities] = replace_handler(
        out.source(abilities),
        "u8* Char_GetAbilities",
        '#include "hooks/mods.h"\n' + bridge("ability.inc"),
    )
    out.headers(characters, "ability_session.h")
    prices = f"{SHOP}/shop.c"
    text = remove_handlers(
        out.source(prices),
        "static void Shop_PickPricePercent",
        "s32 Shop_ApplyPercent",
        "u32 Shop_GetSellPrice",
        "void Shop_BuyConfirm",
        "void Shop_SellConfirm",
    )
    out.files[prices] = text + "\n" + bridge("shop.inc")
    out.headers(SHOP, "session_shop.h")


def load_game(out: Projection) -> None:
    """Route Continue commands after card I/O and before the original effects."""
    characters = f"{MENU}/new_game_characters.c"
    storage = out.source(characters)
    load = f"{MENU}/menu_load_game.c"
    header = f"{MENU}/start_08.h"
    # Both menu overlays read the original filename pattern. Nothing writes it.
    declaration = "extern char g_SaveFileNameFormat[SAVE_CARD_FILENAME_FORMAT_SIZE];"
    declarations = out.source(header)
    if declarations.count(declaration) != 1:
        raise ValueError("unexpected card filename declaration")
    out.files[header] = declarations.replace(
        declaration, declaration.replace("extern char", "extern const char")
    )
    body, count = re.subn(
        r"^char g_SaveFileNameFormat\[",
        "const char g_SaveFileNameFormat[",
        out.source(load),
        flags=re.MULTILINE,
    )
    if count != 1:
        raise ValueError("missing card filename format")
    # Resolve the original order once. Keep the table read-only and local to dispatch.
    table = re.search(
        r"(?:PORT\(const\)\s+)?Callback g_MenuLoadGameStepHandlers\[MENU_LOAD_GAME_STEP_COUNT\]\s*=\s*\{([^}]+)\};",
        storage,
    )
    if not table:
        raise ValueError("missing Continue dispatch")
    handlers = [key.strip() for key in table[1].split(",")]
    expected = [
        "Menu_LoadGameFadeIn",
        "Menu_LoadGameHeaderIn",
        "Menu_LoadGameShowChecking",
        "Menu_LoadGameScanCards",
        "Menu_LoadGameCardPanelIn",
        "Menu_LoadGameChooseCard",
        "Menu_LoadGameReadDirectory",
        "Menu_LoadGameCardPanelOut",
        "Menu_LoadGameSlotsIn",
        "Menu_LoadGameChooseSlot",
        "Menu_LoadGameConfirm",
        "SAVE_RunLoadVerify",
        "Menu_LoadGameSlotsOut",
        "Menu_LoadGameReportStatus",
        "Menu_LoadGameShowMessage",
        "Menu_LoadGameFadeOut",
        "SAVE_RunLoadRestore",
    ]
    if handlers != expected:
        raise ValueError("unexpected Continue dispatch order")
    out.files[characters] = storage[: table.start()] + storage[table.end() :]
    text = replace_handler(
        body,
        "void Menu_UpdateLoadGame",
        "MATCH void Menu_UpdateLoadGame(void) {\n"
        "    static const Callback steps[] = {" + table[1] + "};\n"
        "    _Static_assert(sizeof(steps) / sizeof(*steps) == MENU_LOAD_GAME_STEP_COUNT, "
        '"Continue dispatch size mismatch");\n'
        "    const unsigned step = g_MenuCampStep;\n"
        "    if (step < sizeof(steps) / sizeof(steps[0])) steps[step]();\n}",
    )
    for name in ("ChooseSlot", "ScanCards", "Confirm", "ReportStatus"):
        text = replace_handler(text, f"void Menu_LoadGame{name}")
    for name in ("Verify", "Restore"):
        text = replace_handler(text, f"void SAVE_RunLoad{name}")
    out.files[load] = replace_handler(
        text,
        "void Menu_LoadGameChooseCard",
        bridge("load_menu.inc", "save_record.inc"),
    )


def camp_menu(out: Projection) -> None:
    out.headers(MENU, "session_menu.h")
    load_game(out)
    camp = f"{MENU}/menu_camp.c"
    text = out.source(camp)
    start = text.index("MATCH void Menu_CampChoiceScanCards(")
    end = text.index("MATCH void Menu_UpdateCamp(", start)
    out.files[camp] = text[:start] + bridge("menu.inc") + "\n" + text[end:]
    # The START overlay keeps one exit callback. Its decisions now come from the title choice.
    out.files[camp] += "\n" + bridge("menu_exit.inc")
    screen = f"{MENU}/menu_camp_screen.c"
    text = out.source(screen)
    start = text.index("MATCH static u8 Menu_RollSum(")
    end = text.index("MATCH s32 Menu_ScanSaveCards(", start)
    if (
        text[start:end].count("MATCH ") != 2
        or "Menu_RollPanelIcons(" not in text[start:end]
    ):
        raise ValueError("unexpected panel roll functions")
    out.files[screen] = text[:start] + text[end:]
    name = f"{MENU}/menu_name_entry.c"
    text = out.source(name)
    start = text.index("MATCH void Menu_NameEntryPick(")
    end = text.index("MATCH void Menu_NameEntryEnd(", start)
    text = text[:start] + bridge("picker.inc") + "\n" + text[end:]
    anchor = "    Party_InitDefaults();"
    if text.count(anchor) != 1:
        raise ValueError("unexpected name entry initializer")
    out.files[name] = '#include "session_menu.h"\n' + text.replace(
        anchor,
        anchor + "\n    session_name_reset(g_NameEntryDraft, CHARACTER_NAME_LENGTH);",
    )


def configuration(out: Projection) -> None:
    config = f"{MENU}/menu_config.c"
    text = out.source(config)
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
    out.files[config] = (
        "static void session_begin_config(void);\n"
        + opening
        + bridge("config.inc")
        + "\n"
        + text[end:slide]
        + '#include "hooks/mods.h"\n'
        + bridge("new_game.inc")
    )


def repeat(out: Projection) -> None:
    """Include header macros that reset the repeat mask on entering target selection."""
    files = out.git(
        "grep",
        "-l",
        "-E",
        "g_InputRepeat(Delay|Buttons)",
        out.revision,
        "--",
        "src/*.[ch]",
    )
    query = "src/engine/input/pad/input_repeated_buttons.c"
    for entry in files.splitlines():
        path = entry.split(":", 1)[1]
        text = out.source(path)
        if path == "src/engine/input/pad/pad.h":
            text, declarations = re.subn(
                r"/\* D_[0-9A-F]+ \*/\nextern u16 g_InputRepeat(?:Delay|Buttons);\n",
                "",
                text,
            )
            if declarations != 2 or "g_InputRepeat" in text:
                raise ValueError("unexpected input repeat storage")
        elif path == query:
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
        out.files[path] = text
    if query not in out.files:
        raise ValueError("repeat input source missing")


def resident_storage(out: Projection) -> None:
    """The native emitter allocates resident state from symbols even without C readers."""
    path = "config/symbols/exe+slus_004_22.toml"
    text = out.source(path)
    for name in ("g_InputRepeatDelay", "g_InputRepeatButtons", "g_EncounterSteps"):
        text, removed = re.subn(
            rf"^{name} = \{{[^\n]+\}}\n", "", text, flags=re.MULTILINE
        )
        if removed != 1:
            raise ValueError(f"unexpected resident storage for {name}")
    out.files[path] = text


def save_diary(out: Projection) -> None:
    diary = f"{SHOP}/menu_inn_save.c"
    text = out.files[diary]
    for name in (
        "ChooseSlot",
        "ConfirmCreate",
        "ConfirmOverwrite",
        "CreateSlot",
        "OverwriteSlot",
        "CheckCards",
        "ChoosePort",
        "ReportResult",
    ):
        text = replace_handler(text, f"void Menu_Save{name}")
    out.files[diary] = (
        text + "\n" + bridge("diary.inc", "diary_write.inc", "diary_status.inc")
    )
    out.headers(SHOP, "session_diary.h")
    slots = f"{SHOP}/menu_save_slots.c"
    out.files[slots] = replace_handler(
        out.source(slots),
        "void SAVE_BuildSlotImage",
        bridge("write_record.inc"),
    )
    out.headers(SHOP, "session_menu.h")


def labels(out: Projection) -> None:
    """Replace four duplicate label sets while retaining each overlay's mutable menu state."""
    root = "src/overlays/menu"
    literals = re.compile(
        r"^static (?:u8|char) s_(?:Command|InventoryTitle|AbilityTitle|EquipTitle)\w+"
        r'\[MENU_(?:SHORT|MEDIUM)_LABEL_SIZE\]\s*=\s*"[A-Za-z]+"(?: T_END)?;\n',
        re.MULTILINE,
    )
    tables = re.compile(
        r"^u8\* +g_Menu(?:CommandLabels|InventoryTitles|AbilityListNames|EquipTitles)"
        r"\[\w+\]\s*=\s*\{[^}]+\};\n",
        re.MULTILINE,
    )
    for folder, files in (
        ("bate/00", ("menu_command_labels", "menu_inventory_titles")),
        ("shisu/00", ("menu_command_labels", "menu_inventory_titles")),
        ("shop/00", ("menu_windows", "shop_category_labels")),
        ("start/08", ("new_game_characters",)),
    ):
        removed = pointers = 0
        for name in files:
            path = f"{root}/{folder}/{name}.c"
            source = out.files[path] if path in out.files else out.source(path)
            source, count = literals.subn("", source)
            removed += count
            out.files[path], count = tables.subn("", source)
            pointers += count
            if (
                name == "shop_category_labels"
                and re.sub(
                    r'#include "shop_00.h"|/\*[^*]*\*/', "", out.files[path]
                ).strip()
            ):
                raise ValueError(f"unhandled storage in retired {path}")
        if (removed, pointers) != (37, 4):
            raise ValueError(
                f"unexpected menu labels in {folder}: {removed}, {pointers}"
            )

    # Draw hooks accept writable text. Keep a single buffer for both measurement
    # and display, with a trailing zero beyond the complete draw span.
    out.headers(f"{root}/shared", "session_labels.h")
    header = '#include "overlays/menu/shared/session_labels.h"\n'
    for name, group, lookup in (
        ("CommandWindows", "COMMAND", "g_MenuCommandRows[row][1 + i]"),
        ("InventoryWindow", "INVENTORY", "task->v.items.group"),
        ("EquipChoiceWindow", "EQUIPMENT", "task->v.equip.category"),
    ):
        path = f"{root}/shared/Menu_Draw{name}.inc.c"
        text = out.source(path)
        if group == "COMMAND":
            declaration, variable = "u8* label;", "label"
            line = f"label       = g_MenuCommandLabels[{lookup}];"
        else:
            declaration, variable = "u8** title;", "title"
            table = "Inventory" if group == "INVENTORY" else "Equip"
            line = f"title   = &g_Menu{table}Titles[{lookup}];"
            text = text.replace("*title)", "title)")
        if text.count(declaration) != 1 or text.count(line) != 1:
            raise ValueError(f"unexpected label draw in {path}")
        text = text.replace(declaration, f"u8 {variable}[MENU_LABEL_LENGTH + 1];")
        out.files[path] = header + text.replace(
            line,
            f"session_menu_label(LABEL_{group}, {lookup}, {variable}, sizeof({variable}));",
        )

    for name in (
        "shared/Menu_DrawAbilityList.inc",
        "shisu/00/menu_windows",
        "start/08/menu_inventory_windows",
    ):
        path = f"{root}/{name}.c"
        text = out.source(path)
        refs = re.findall(r"g_MenuAbilityListNames\[([^\]]+)\]", text)
        if len(refs) != 2 or refs[0] != refs[1]:
            raise ValueError(f"unexpected ability heading in {path}")
        marker = f"g_MenuAbilityListNames[{refs[0]}]"
        before = text.rindex("\n", 0, text.index(marker))
        draw = f"""
    u8 heading[MENU_LABEL_LENGTH + 1];
    session_menu_label(LABEL_ABILITY, {refs[0]}, heading, sizeof(heading));"""
        out.files[path] = (
            header + text[:before] + draw + text[before:].replace(marker, "heading")
        )
