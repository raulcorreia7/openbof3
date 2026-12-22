#include <bof3/domain/menu/ability_use.hpp>
#include <bof3/domain/menu/camp_cards.hpp>
#include <bof3/domain/menu/shop_list_cursor.hpp>

#include "session_menu.h"

#include <cstring>

namespace {

using namespace bof3::domain;
using namespace bof3::domain::menu;

constexpr bof3::u32 kSaveSlotArenaAddr = 0x801A0EA0u;
constexpr bof3::usize kThreadWindowBusyOffset = 0x120u;
constexpr bof3::usize kPadPressedOffset = 0x04u;
constexpr bof3::usize kThreadGameSubstateOffset = 0x62u;
constexpr bof3::i32 kHookEventAbilityUse = 0x2E;
constexpr bof3::i32 kByteMask = 0xFF;
constexpr bof3::u32 kByteMaskU = 0xFFu;
constexpr bof3::i32 kAbilityPct40 = 0x28;
constexpr bof3::i32 kAbilityPct120 = 0x78;
constexpr bof3::i32 kItemCannotUseResult = 2;
constexpr bof3::i32 kItemNoEffectResult = 3;
constexpr bof3::u16 kHerbRestoreAmount = 20u;
constexpr bof3::i32 kAbilityCannotUseResult = 3;
constexpr bof3::u32 kCharNameLength = 5u;
constexpr bof3::u32 kNameGridRows = 5u;
constexpr bof3::u32 kNameGridCols = 13u;
constexpr bof3::u8 kNameGridDefaultPage = 2u;
constexpr bof3::u16 kNameEntryQuitSubstate = 2u;
constexpr bof3::u16 kNameEntryDoneSubstate = 4u;
constexpr bof3::u32 kBackdropLayer = 2u;
constexpr bof3::i32 kBackdropTpageX0 = 704;
constexpr bof3::i32 kBackdropTpageX1 = 576;
constexpr bof3::i32 kBackdropTpageY = 256;
constexpr bof3::i16 kBackdropIcon0X = 0x1A;
constexpr bof3::i16 kBackdropIcon0Y = 0x18;
constexpr bof3::i16 kBackdropIcon1X = 0x10A;
constexpr bof3::i16 kBackdropIcon1Y = 0x88;
constexpr bof3::i16 kBackdropIcon2X = -6;
constexpr bof3::i16 kBackdropIcon3X = 0xDA;
constexpr bof3::i16 kBackdropLowerIconY = 0x1C;

extern "C" {
void* psx_host_ptr(bof3::u32 address);
bof3::i32 Port_HookEvent(bof3::i32 event_id, ...);
bof3::i32 INPUT_GetRepeatedButtons(bof3::i32 mask);
void SND_SEPlay(bof3::u32 se_id);
bof3::u8 Char_HPRestore(bof3::u32 target, bof3::u16 amount, bof3::u32 battle_record);
bof3::u8 Char_ClearStatus(bof3::u32 target, bof3::u32 mask, bof3::u32 battle_record);
bof3::u8 Char_AbilityGetCost(bof3::u32 char_index, bof3::u32 ability, bof3::u32 mode);
bof3::u8 Party_CountOrder(bof3::i32 mode);
void Party_InitDefaults(void);
void Menu_DrawNameEntryScreen(void);
void UI_ModeSet(bof3::u32 mode);
void SAVE_AccessFile__emi_etc_start_09(bof3::i32 op, const void* name, bof3::i32 mode, bof3::i32 count,
                                       bof3::i32 offset);
bof3::u8 SAVE_ScanDirectory(const bof3::u8* pattern, bof3::i32 max_len);
void GFX_AddPrim(bof3::u32 layer, bof3::i32 size);
void SetDrawMode(void* prim, bof3::i32 dfe, bof3::i32 dtd, bof3::i32 tpage, void* tw);
void SetSprt(void* prim);
void SetTile(void* prim);
void SetSemiTrans(void* prim, bof3::i32 abe);
bof3::u16 GetTPage(bof3::i32 tp, bof3::i32 abr, bof3::i32 x, bof3::i32 y);
bof3::u16 GetClut(bof3::i32 x, bof3::i32 y);

extern bof3::u8 g_SaveData[];
extern bof3::u8 g_Game[];
extern const AbilityHandler g_MenuAbilityUseHandlers[];
extern bof3::u8 g_NameEntryDraft[];
extern bof3::u8* g_NameEntryBuffer;
extern bof3::u8 g_AreaDrawFlags;
extern bof3::u8 g_NameEntryCharIndex;
extern bof3::u8 g_NameEntryGridRow;
extern bof3::u8 g_NameEntryGridCol;
extern bof3::u8 g_NameEntryGridPage;
extern bof3::u8 g_NameEntryDimmed;
extern const bof3::u8 g_NameEntryGrid__emi_etc_start_08[3][5][13];
extern bof3::u8 g_MenuCampStep;
extern bof3::u8 g_PadStates[];
extern bof3::u8 g_SysThreads[];
extern bof3::i32 g_SaveCardPort;
extern bof3::i32 g_SaveCardStatus;
extern const bof3::u8 g_SaveCardDirectory[];
extern const bof3::u8 g_SaveFileNameFormat[];
extern const bof3::u8 g_SaveScanPattern[];
extern const bof3::u8 g_MenuBackdropSprites[];
extern bof3::u8* g_GfxPrimCursor;
extern bof3::u8 g_SaveSlots__emi_etc_start_08[];
extern bof3::u8 g_SaveSlotCount__emi_etc_start_08;
} // extern "C"

bof3::u16 pad_pressed() noexcept {
    return read_at<bof3::u16>(g_PadStates, kPadPressedOffset);
}

bool window_effect_busy() noexcept {
    return read_at<bof3::u16>(g_SysThreads, kThreadWindowBusyOffset) != 0u;
}

void hook_ability_use(bof3::i32 user, bof3::i32 target, bof3::i32 ability) {
    (void)Port_HookEvent(kHookEventAbilityUse, user, target, ability);
}

bof3::i32 cmp_card_name(const bof3::u8* a, const bof3::u8* b, bof3::i32 n) {
    return std::strncmp(reinterpret_cast<const char*>(a), reinterpret_cast<const char*>(b),
                        static_cast<bof3::usize>(n));
}

void add_layer_draw_mode(bof3::u32 layer, bof3::i32 tpage) {
    SetDrawMode(g_GfxPrimCursor, 0, 0, tpage, nullptr);
    GFX_AddPrim(layer, static_cast<bof3::i32>(kPrimSizeDrMode));
}

void add_ui_draw_mode(bof3::i32 tpage) {
    add_layer_draw_mode(kMenuUiLayer, tpage);
}

void draw_icon_sprite(bof3::i16 x, bof3::i16 y, bof3::u8 icon, bof3::u8 layer) {
    draw_menu_icon_sprite(&g_GfxPrimCursor, g_MenuBackdropSprites, x, y, icon, layer, &SetSprt, &GetClut, &GFX_AddPrim);
}

} // namespace

extern "C" {

bof3::i32 Menu_Ability_RestoreHPByInt20(bof3::i32 char_idx, bof3::i32 target_idx, bof3::i32 rec_idx) {
    const bof3::u16 amt = heal_amount_int20(g_SaveData, static_cast<bof3::u8>(char_idx));
    return ability_result(Char_HPRestore(target_idx & kByteMask, amt, rec_idx & kByteMask) & kByteMaskU);
}

bof3::i32 Menu_Ability_RestoreHPByInt40(bof3::i32 char_idx, bof3::i32 target_idx, bof3::i32 rec_idx) {
    const bof3::u16 amt = heal_amount_int_pct(g_SaveData, static_cast<bof3::u8>(char_idx), kAbilityPct40);
    return ability_result(Char_HPRestore(target_idx & kByteMask, amt, rec_idx & kByteMask) & kByteMaskU);
}

bof3::i32 Menu_Ability_RestoreHPFull(bof3::i32, bof3::i32 target_idx, bof3::i32 rec_idx) {
    return ability_result(Char_HPRestore(target_idx & kByteMask, 0u, rec_idx & kByteMask) & kByteMaskU);
}

bof3::i32 Menu_Ability_RestoreHPByInt40Party(bof3::i32 char_idx, bof3::i32, bof3::i32 rec_idx) {
    return ability_restore_hp_party(g_SaveData, g_Game, char_idx, rec_idx, kAbilityPct40, &Party_CountOrder,
                                    &Char_HPRestore);
}

bof3::i32 Menu_Ability_RestoreHPByInt120Party(bof3::i32 char_idx, bof3::i32, bof3::i32 rec_idx) {
    return ability_restore_hp_party(g_SaveData, g_Game, char_idx, rec_idx, kAbilityPct120, &Party_CountOrder,
                                    &Char_HPRestore);
}

bof3::i32 Menu_Ability_CurePoison(bof3::i32, bof3::i32 target_idx, bof3::i32 rec_idx) {
    return ability_result(Char_ClearStatus(target_idx & kByteMask, kStatusPoisoned, rec_idx & kByteMask) & kByteMaskU);
}

bof3::i32 Menu_Ability_NoEffect(bof3::i32, bof3::i32, bof3::i32) {
    return kAbilityResultNoEffect;
}

bof3::i32 Menu_Ability_CureConfusionPoison(bof3::i32, bof3::i32 target_idx, bof3::i32 rec_idx) {
    return ability_result(Char_ClearStatus(target_idx & kByteMask, kStatusConfusePoison, rec_idx & kByteMask) &
                          kByteMaskU);
}

bof3::i32 Menu_Ability_RestoreHPFullCureConfusionPoison(bof3::i32, bof3::i32 target_idx, bof3::i32 rec_idx) {
    const auto target = static_cast<bof3::u8>(target_idx);
    const auto rec = static_cast<bof3::u8>(rec_idx);
    bof3::u8 res = Char_HPRestore(target, 0u, rec);
    res = static_cast<bof3::u8>(res | Char_ClearStatus(target, kStatusConfusePoison, rec));
    return ability_result(res);
}

bof3::i32 Menu_Ability_Use(bof3::i32 char_idx, bof3::i32 target_idx, bof3::i32 ability_id, bof3::i32 use_battle) {
    return use_menu_ability(g_SaveData, g_Game, char_idx, target_idx, ability_id, use_battle, g_MenuAbilityUseHandlers,
                            &Char_AbilityGetCost, &hook_ability_use);
}

bof3::i32 Menu_Item_CannotUse(bof3::i32, bof3::i32) {
    return kItemCannotUseResult;
}

bof3::i32 Menu_Item_RestoreHP20(bof3::i32 char_idx, bof3::i32 rec_idx) {
    return (Char_HPRestore(char_idx & kByteMask, kHerbRestoreAmount, rec_idx & kByteMask) & kByteMaskU) == 0u
               ? kItemNoEffectResult
               : 0;
}

void Menu_NameEntryInit(void) {
    Party_InitDefaults();
    session_name_reset(g_NameEntryDraft, kCharNameLength);
    g_NameEntryBuffer = g_NameEntryDraft;
    g_AreaDrawFlags = 1u;
    g_NameEntryCharIndex = 0u;
    g_NameEntryGridRow = 0u;
    g_NameEntryGridCol = 0u;
    g_NameEntryGridPage = kNameGridDefaultPage;
    Menu_DrawNameEntryScreen();
    UI_ModeSet(1u);
    g_MenuCampStep = static_cast<bof3::u8>(g_MenuCampStep + 1u);
}

void Menu_NameEntryFadeIn(void) {
    Menu_DrawNameEntryScreen();
    if (!window_effect_busy()) {
        g_MenuCampStep = static_cast<bof3::u8>(g_MenuCampStep + 1u);
    }
}

void Menu_NameEntryPick(void) {
    Menu_DrawNameEntryScreen();
    const bof3::u16 pressed = pad_pressed();
    const bof3::i32 repeated =
        INPUT_GetRepeatedButtons(pressed & (kPadDirectional | kPadL1 | kPadL2 | kPadR1 | kPadR2));
    const NameButtons buttons{
        static_cast<bof3::u8>((repeated & kPadUp) != 0),
        static_cast<bof3::u8>((repeated & kPadDown) != 0),
        static_cast<bof3::u8>((repeated & kPadLeft) != 0),
        static_cast<bof3::u8>((repeated & kPadRight) != 0),
        static_cast<bof3::u8>((pressed & kPadCross) != 0),
        static_cast<bof3::u8>((pressed & kPadCircle) != 0 || (repeated & (kPadR1 | kPadR2)) != 0),
        static_cast<bof3::u8>((pressed & kPadSquare) != 0 || (repeated & (kPadL1 | kPadL2)) != 0),
        static_cast<bof3::u8>((pressed & kPadTriangle) != 0),
        static_cast<bof3::u8>((pressed & kPadStart) != 0),
    };
    const NameView view =
        session_name_step(buttons, &g_NameEntryGrid__emi_etc_start_08[g_NameEntryGridPage][0][0], kNameGridRows,
                          kNameGridCols, g_NameEntryDraft, g_SaveData + kSaveCharactersOffset, kCharNameLength);
    g_NameEntryGridRow = view.row;
    g_NameEntryGridCol = view.column;
    g_NameEntryCharIndex = view.slot;
    if (view.changed != 0u) g_NameEntryDimmed = 0u;
    if (view.movement >= 0) SND_SEPlay(kSeCommonBase + static_cast<bof3::u32>(view.movement));
    if (view.selection >= 0) SND_SEPlay(kSeCommonBase + static_cast<bof3::u32>(view.selection));
    if (view.quit != 0u) {
        g_MenuCampStep = 0u;
        write_at<bof3::u16>(g_SysThreads, kThreadGameSubstateOffset, kNameEntryQuitSubstate);
    }
    if (view.press_start != 0u) {
        write_at<bof3::u16>(g_PadStates, kPadPressedOffset, static_cast<bof3::u16>(pad_pressed() | kPadStart));
    }
    if (view.edit >= 0) SND_SEPlay(kSeCommonBase + static_cast<bof3::u32>(view.edit));
    if (view.confirmed != 0u) {
        UI_ModeSet(0u);
        g_MenuCampStep = static_cast<bof3::u8>(g_MenuCampStep + 1u);
    }
}

void Menu_NameEntryEnd(void) {
    if (!window_effect_busy()) {
        g_MenuCampStep = 0u;
        write_at<bof3::u16>(g_SysThreads, kThreadGameSubstateOffset, kNameEntryDoneSubstate);
    } else {
        Menu_DrawNameEntryScreen();
    }
}

bof3::i32 Menu_ScanSaveCards(void) {
    return scan_save_cards(&g_SaveCardPort, &g_SaveCardStatus, g_SaveCardDirectory, g_SaveFileNameFormat,
                           g_SaveScanPattern, &SAVE_AccessFile__emi_etc_start_09, &SAVE_ScanDirectory, &cmp_card_name);
}

void Menu_DrawBackdrop(void) {
    add_layer_draw_mode(kBackdropLayer, GetTPage(1, 1, kBackdropTpageX0, kBackdropTpageY));
    draw_icon_sprite(kBackdropIcon0X, kBackdropIcon0Y, 0u, static_cast<bof3::u8>(kBackdropLayer));
    draw_icon_sprite(kBackdropIcon1X, kBackdropIcon1Y, 1u, static_cast<bof3::u8>(kBackdropLayer));
    add_layer_draw_mode(kBackdropLayer, GetTPage(1, 1, kBackdropTpageX1, kBackdropTpageY));
    draw_icon_sprite(kBackdropIcon2X, kBackdropLowerIconY, 2u, static_cast<bof3::u8>(kBackdropLayer));
    draw_icon_sprite(kBackdropIcon3X, kBackdropLowerIconY, 3u, static_cast<bof3::u8>(kBackdropLayer));
}

void Menu_DrawShadowBand(bof3::i16 tile_x, bof3::u8 tile_type) {
    draw_menu_shadow_band(&g_GfxPrimCursor, tile_x, tile_type, &add_ui_draw_mode, &SetTile, &SetSemiTrans,
                          &GFX_AddPrim);
}

void Menu_ClearSaveSlots__emi_etc_start_08(void) {
    clear_save_slots(g_SaveSlots__emi_etc_start_08, g_SaveSlotCount__emi_etc_start_08, g_SaveCardDirectory,
                     &SAVE_AccessFile__emi_etc_start_09,
                     static_cast<const bof3::u8*>(psx_host_ptr(kSaveSlotArenaAddr)));
}

bof3::i32 Menu_Ability_CannotUse(bof3::i32, bof3::i32, bof3::i32) {
    return kAbilityCannotUseResult;
}

} // extern "C"
