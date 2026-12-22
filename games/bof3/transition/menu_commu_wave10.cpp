#include <bof3/domain/commu/casino_bet.hpp>
#include <bof3/domain/menu/ability_use.hpp>
#include <bof3/domain/menu/camp_cards.hpp>
#include <bof3/domain/menu/shop_list_cursor.hpp>

#include "session_menu.h"

#include <cstring>

namespace {

using bof3::domain::StepCallback;
using namespace bof3::domain;
using namespace bof3::domain::menu;

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::u32 kSaveSlotArenaAddr = 0x801A0EA0u;
constexpr bof3::usize kThreadWindowBusyOffset = 0x120u;
constexpr bof3::usize kMenuStepOffset = 0x00u;
constexpr bof3::usize kMenuSubStepOffset = 0x01u;
constexpr bof3::usize kMenuStateOffset = 0x02u;
constexpr bof3::usize kPadPressedOffset = 0x04u;
constexpr bof3::usize kSaveZennyOffset = 0x678u;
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
constexpr bof3::usize kInputSlotConfirm = 7u;
constexpr bof3::usize kInputSlotCancel = 8u;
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
constexpr bof3::u8 kPanelShopId = 7u;
constexpr bof3::u8 kPanelModeShopMain = 0x0Fu;
constexpr bof3::u8 kPanelModeShopDetail = 0x10u;
constexpr bof3::u8 kPanelModeShopPrice = 0x11u;
constexpr bof3::u8 kPanelModeShopCursor = 3u;
constexpr bof3::u8 kPanelStateOpen = 2u;
constexpr bof3::u8 kPanelStateClose = 1u;
constexpr bof3::u8 kPanelStateHold = 3u;
constexpr bof3::usize kShopCursorPanelIndex = 21u;
constexpr bof3::usize kShopDetailPanelIndex = 2u;
constexpr bof3::usize kShopPricePanelIndex = 3u;
constexpr bof3::usize kShopHeaderMessageOffset = 0x10u;
constexpr bof3::u16 kShopListHeaderMessageId = 0x32u;
constexpr bof3::u16 kShopDetailHeaderBase = 0x122u;
constexpr bof3::u8 kShopRowsMarkHidden = 0x7Fu;
constexpr bof3::i16 kShopMainPosX = 0x14;
constexpr bof3::i16 kShopMainPosY = -0x14;
constexpr bof3::i16 kShopListPosX = -0x64;
constexpr bof3::i16 kShopListPosY = 0x3E;
constexpr bof3::i16 kShopDetailPosX = 320;
constexpr bof3::i16 kShopDetailPosY = 0x3F;
constexpr bof3::i16 kShopPricePosX = 0xB4;
constexpr bof3::i16 kShopPricePosY = 0xF0;
constexpr bof3::i16 kShopCursorOffsetX = 4;
constexpr bof3::i16 kShopCursorOffsetY = 0x1A;
constexpr bof3::i16 kShopRowHeight = 0x0D;
constexpr bof3::usize kBateCursorPanelIndex = 4u;
constexpr bof3::usize kBateDescMessageOffset = 0x60u;
constexpr bof3::usize kBatePromptMessageOffset = 0x88u;
constexpr bof3::u16 kBatePromptMessageId = 0xDCu;
constexpr bof3::i16 kBateCursorOffsetX = 6;
constexpr bof3::i16 kBateCursorOffsetY = 0x57;
constexpr bof3::i16 kBateRowHeight = 13;
constexpr bof3::u8 kBateArmorSlotMask = 3u;
constexpr bof3::u8 kBateSelUnset = 0xFFu;
constexpr bof3::u32 kSeCursorOffset = 1u;
constexpr bof3::u32 kSeOpenOffset = 2u;
constexpr bof3::u32 kSeConfirmOffset = 3u;
constexpr bof3::u32 kSeCancelOffset = 6u;
constexpr bof3::u32 kSeErrorOffset = 7u;
constexpr bof3::u8 kShopOpenWaitFrames = 6u;
constexpr bof3::u8 kShopDetailWaitFrames = 8u;
constexpr bof3::u8 kShopCloseWaitFrames = 0x0Au;
constexpr bof3::u8 kBateOpenWaitFrames = 4u;
constexpr bof3::u8 kBateCloseWaitFrames = 5u;

struct FairyGift {
    bof3::u16 threshold;
    bof3::u8 item;
    bof3::u8 category;
};

struct FairyRewardRoll {
    bof3::u8 chance;
    bof3::u8 weights[3];
};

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
void UI_PanelResetTasks(void);
void Menu_DrawClutStrip__emi_etc_bate_00(bof3::i32 clut);
void Menu_BateInitEquipPanels(void);
bof3::u16 Item_GetDescription(bof3::i32 category, bof3::u8 item);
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
void FairyCasino_DrawZennyWindow(bof3::i32 x, bof3::i32 y);
void FairyCasino_DrawValueWindow(bof3::i32 x, bof3::i32 y, bof3::u32 digits);
void FairyCasino_DrawCellUnderline(bof3::i32 x, bof3::i32 y);
void Shop_UpdateStep9(void);

// Callback references for read-only menu handler tables.
void Menu_RunBateStep3Sub0(void);
void Menu_BateStatsCount(void);
void Menu_BateStatsEnd(void);
void Shisu_Begin(void);
void Menu_UpdateShisuStep1(void);
void Menu_UpdateShisuStep2(void);
void Menu_UpdateShisuStep3(void);
void Shisu_End(void);
void Shisu_FadeInStart(void);
void Shisu_FadeInWait(void);
void Shisu_FadeOutStart(void);
void Shisu_FadeOutWait(void);
void Shisu_RunCommandMenu(void);
void Shisu_RunIngredientMenu(void);
void Menu_RunShisuStep2Sub2(void);
void Menu_SetState(void);
void Shisu_WaitModelsReady(void);
void Shisu_StartColorFade(void);
void Shisu_FadeColorsUp(void);
void Shisu_StepColorFade(void);
void Menu_DoNothing__emi_etc_shisu_00(void);
void Shisu_TurnBaseRight(void);
void Shisu_TurnBaseStep(void);
void Shisu_DropBase(void);
void Shisu_BaseHold(void);
void Shisu_ToppingIdle(void);
void Shisu_TurnToppingLeft(void);
void Shisu_TurnToppingStep(void);
void Shisu_ToppingFall(void);
void Shisu_ToppingHold(void);
void Shisu_TurnToppingRight(void);
void UI_CursorDrawPanel(void);
void Menu_UpdateShisuTask1(void);
void Shisu_UpdateCommandPanel(void);
void Menu_UpdateShisuTask3(void);
void Shisu_TaskPanelIdle(void);
void Shisu_Task1PanelSlideOut(void);
void Shisu_Task1PanelSlideIn(void);
void Shisu_Task2PanelSlideOut(void);
void Menu_AdvancePanelY__emi_etc_shisu_00(void);
void Shisu_Task3PanelSlideOut(void);
void Shisu_Task3PanelSetPosX(void);
void Menu_SelectScreen(void);
void Menu_ScreenStep1(void);
void Shop_RunScreen(void);
void Menu_UpdateInn(void);
void Menu_UpdateInoculation(void);
void Menu_UpdatePartySwap(void);
void Menu_UpdateSkillInk(void);
void Master_PickQuitter__emi_etc_shop_00(void);
void Shop_UpdateCampRest(void);
void Shop_RunOpen(void);
void Shop_RunCommandChoice(void);
void Shop_RunBuy(void);
void Shop_RunSell(void);
void Shop_WaitClose(void);
void Shop_OpenSlideIn(void);
void Shop_OpenWait(void);
void Shop_SelectBuyOrSell(void);
void Shop_BuyOpen(void);
void Shop_BuyChooseItem(void);
void Shop_BuyChooseCount(void);
void Shop_BuyConfirm(void);
void Shop_BuyAskEquip(void);
void Shop_BuyChooseMember(void);
void Shop_BuyEquip(void);
void Shop_BuyEquipMessage(void);
void Shop_SellOpen(void);
void Shop_SellChooseItem(void);
void Shop_SellChooseCount(void);
void Shop_SellConfirm(void);
void Shop_SellEnd(void);
void Shop_SellOnlyOpen(void);
void Shop_SellOnlySlideIn(void);
void Shop_RunSellOnlySell(void);
void Shop_SellOnlyClose(void);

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
extern bof3::u16 g_InputMasks[];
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
extern bof3::u8 g_MenuStep[];
extern bof3::u8 g_MenuBateMode;
extern const StepCallback g_MenuBateStepHandlers[];
extern const StepCallback g_MenuBateStep2SubStepHandlers[];
extern const StepCallback g_MenuBateStep2Sub0StepHandlers[];
extern const StepCallback g_MenuBateStep2Sub1StepHandlers[];
extern const bof3::u8 g_BateBeydName[];
extern bof3::u8 g_BateEquipState[];
extern bof3::u8 g_ConfigSelect;
extern bof3::u8 g_InoculationState[];
extern bof3::u8 g_UIPanelTasks[];
extern bof3::u8* g_UIPanelCurrent;
extern const StepCallback g_ShopStep9SubStepHandlers[];
extern const StepCallback g_ShopStep9Sub0StepHandlers[];
extern const StepCallback g_ShopStep9Sub1StepHandlers[];
extern const StepCallback g_ShopStep9Sub2StepHandlers[];
extern const StepCallback g_ShopPanelModeHandlers[];
extern bof3::i32 g_CasinoStake;
extern bof3::u8 g_Commu02Selection;
extern bof3::u8 g_Commu02Tick;
extern bof3::u8 g_CommuStep__emi_etc_commu00_00;
extern bof3::u8 g_CommuSubStep__emi_etc_commu00_00;
extern bof3::u8 g_CommuSubSubStep__emi_etc_commu00_00;
} // extern "C"

bof3::u8* get_scratch() noexcept {
    return static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
}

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

void shop9_init_main_panels() {
    bof3::u8* const p0 = g_UIPanelTasks;
    p0[kPanelIdOffset] = kPanelShopId;
    p0[kPanelModeOffset] = 0u;
    p0[kPanelStateOffset] = kPanelStateOpen;
    p0[kPanelActiveOffset] = 1u;
    write_at<bof3::i16>(p0, kPanelPosXOffset, kShopMainPosX);
    write_at<bof3::i16>(p0, kPanelPosYOffset, kShopMainPosY);
    write_at<bof3::u16>(g_UIPanelTasks, kShopHeaderMessageOffset, 0u);
    bof3::u8* const p21 = g_UIPanelTasks + kShopCursorPanelIndex * kPanelStride;
    p21[kPanelActiveOffset] = 0u;
    p21[kPanelModeOffset] = kPanelModeShopCursor;
    p21[kPanelIdOffset] = kPanelShopId;
    bof3::u8* const p1 = g_UIPanelTasks + kPanelStride;
    p1[kPanelActiveOffset] = 1u;
    p1[kPanelIdOffset] = kPanelShopId;
    p1[kPanelModeOffset] = kPanelModeShopMain;
    p1[kPanelStateOffset] = kPanelStateOpen;
    write_at<bof3::i16>(p1, kPanelPosXOffset, kShopListPosX);
    write_at<bof3::i16>(p1, kPanelPosYOffset, kShopListPosY);
    p1[kPanelScrollOffset] = 0u;
    p1[kPanelScrollOffset + 1u] = 0u;
    p1[kPanelRowsFirstOffset] = 0u;
    p1[kPanelRowsCursorOffset] = 0u;
    p1[kPanelRowsMarkOffset] = kShopRowsMarkHidden;
}

void shop9_init_detail_panels() {
    bof3::u8* const p2 = g_UIPanelTasks + kShopDetailPanelIndex * kPanelStride;
    p2[kPanelActiveOffset] = 1u;
    p2[kPanelIdOffset] = kPanelShopId;
    p2[kPanelModeOffset] = kPanelModeShopDetail;
    p2[kPanelStateOffset] = kPanelStateOpen;
    write_at<bof3::i16>(p2, kPanelPosXOffset, kShopDetailPosX);
    write_at<bof3::i16>(p2, kPanelPosYOffset, kShopDetailPosY);
    p2[kPanelVarsOffset + 2u] = g_UIPanelTasks[kPanelStride + kPanelFlagsOffset];
    bof3::u8* const p3 = g_UIPanelTasks + kShopPricePanelIndex * kPanelStride;
    p3[kPanelActiveOffset] = 1u;
    p3[kPanelIdOffset] = kPanelShopId;
    p3[kPanelModeOffset] = kPanelModeShopPrice;
    p3[kPanelStateOffset] = kPanelStateOpen;
    write_at<bof3::i16>(p3, kPanelPosXOffset, kShopPricePosX);
    write_at<bof3::i16>(p3, kPanelPosYOffset, kShopPricePosY);
}

} // namespace

extern "C" {

extern const StepCallback g_MenuBateStep3StepHandlers[3] = {
    &Menu_RunBateStep3Sub0,
    &Menu_BateStatsCount,
    &Menu_BateStatsEnd,
};

extern const StepCallback g_ShisuStepHandlers[5] = {
    &Shisu_Begin, &Menu_UpdateShisuStep1, &Menu_UpdateShisuStep2, &Menu_UpdateShisuStep3, &Shisu_End,
};
extern const StepCallback g_ShisuStep1SubStepHandlers[2] = {&Shisu_FadeInStart, &Shisu_FadeInWait};
extern const StepCallback g_ShisuStep3SubStepHandlers[2] = {&Shisu_FadeOutStart, &Shisu_FadeOutWait};
extern const StepCallback g_ShisuStep2SubStepHandlers[3] = {
    &Shisu_RunCommandMenu,
    &Shisu_RunIngredientMenu,
    &Menu_RunShisuStep2Sub2,
};
extern const StepCallback g_ShisuStep2Sub2StepHandlers[5] = {
    &Menu_SetState, &Shisu_WaitModelsReady, &Shisu_StartColorFade, &Shisu_FadeColorsUp, &Shisu_StepColorFade,
};
extern const StepCallback g_ShisuBaseModeHandlers[5] = {
    &Menu_DoNothing__emi_etc_shisu_00, &Shisu_TurnBaseRight, &Shisu_TurnBaseStep, &Shisu_DropBase, &Shisu_BaseHold,
};
extern const StepCallback g_ShisuToppingModeHandlers[6] = {
    &Shisu_ToppingIdle, &Shisu_TurnToppingLeft, &Shisu_TurnToppingStep,
    &Shisu_ToppingFall, &Shisu_ToppingHold,     &Shisu_TurnToppingRight,
};
extern const StepCallback g_ShisuTaskStepHandlers[4] = {
    &UI_CursorDrawPanel,
    &Menu_UpdateShisuTask1,
    &Shisu_UpdateCommandPanel,
    &Menu_UpdateShisuTask3,
};
extern const StepCallback g_ShisuTask1StepHandlers[3] = {
    &Shisu_TaskPanelIdle,
    &Shisu_Task1PanelSlideOut,
    &Shisu_Task1PanelSlideIn,
};
extern const StepCallback g_ShisuTask2StepHandlers[3] = {
    &Shisu_TaskPanelIdle,
    &Shisu_Task2PanelSlideOut,
    &Menu_AdvancePanelY__emi_etc_shisu_00,
};
extern const StepCallback g_ShisuTask3StepHandlers[3] = {
    &Shisu_TaskPanelIdle,
    &Shisu_Task3PanelSlideOut,
    &Shisu_Task3PanelSetPosX,
};

extern const char g_FairyRecordFormat[4] = "%d";
extern const FairyGift g_FairyGifts[20] = {
    {1, 3, 0},   {2, 10, 0},  {4, 4, 0},   {7, 30, 0},  {8, 4, 0},    {11, 13, 0},  {16, 5, 0},
    {21, 21, 0}, {26, 22, 0}, {31, 25, 0}, {41, 26, 0}, {51, 27, 0},  {61, 28, 0},  {71, 29, 0},
    {77, 27, 3}, {78, 29, 0}, {81, 30, 0}, {91, 8, 0},  {201, 25, 3}, {500, 26, 3},
};
extern const FairyRewardRoll g_FairyExploreRewardRolls[3] = {
    {65, {30, 5, 100}},
    {55, {25, 20, 100}},
    {25, {30, 30, 15}},
};

extern const StepCallback g_MenuScreenStepHandlers[11] = {
    &Menu_SelectScreen,    &Menu_ScreenStep1,    &Shop_RunScreen,
    &Menu_UpdateInn,       &Menu_ScreenStep1,    &Menu_UpdateInoculation,
    &Menu_UpdatePartySwap, &Menu_UpdateSkillInk, &Master_PickQuitter__emi_etc_shop_00,
    &Shop_UpdateStep9,     &Shop_UpdateCampRest,
};
extern const StepCallback g_ShopScreenStepHandlers[5] = {
    &Shop_RunOpen, &Shop_RunCommandChoice, &Shop_RunBuy, &Shop_RunSell, &Shop_WaitClose,
};
extern const StepCallback g_ShopOpenStepHandlers[2] = {&Shop_OpenSlideIn, &Shop_OpenWait};
extern const StepCallback g_ShopCommandChoiceStepHandlers[1] = {&Shop_SelectBuyOrSell};
extern const StepCallback g_ShopBuyStepHandlers[8] = {
    &Shop_BuyOpen,     &Shop_BuyChooseItem,   &Shop_BuyChooseCount, &Shop_BuyConfirm,
    &Shop_BuyAskEquip, &Shop_BuyChooseMember, &Shop_BuyEquip,       &Shop_BuyEquipMessage,
};
extern const StepCallback g_ShopSellStepHandlers[5] = {
    &Shop_SellOpen, &Shop_SellChooseItem, &Shop_SellChooseCount, &Shop_SellConfirm, &Shop_SellEnd,
};
extern const StepCallback g_ShopSellOnlyStepHandlers[4] = {
    &Shop_SellOnlyOpen,
    &Shop_SellOnlySlideIn,
    &Shop_RunSellOnlySell,
    &Shop_SellOnlyClose,
};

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
    if (view.changed != 0u) {
        g_NameEntryDimmed = 0u;
    }
    if (view.movement >= 0) {
        SND_SEPlay(kSeCommonBase + static_cast<bof3::u32>(view.movement));
    }
    if (view.selection >= 0) {
        SND_SEPlay(kSeCommonBase + static_cast<bof3::u32>(view.selection));
    }
    if (view.quit != 0u) {
        g_MenuCampStep = 0u;
        write_at<bof3::u16>(g_SysThreads, kThreadGameSubstateOffset, kNameEntryQuitSubstate);
    }
    if (view.press_start != 0u) {
        write_at<bof3::u16>(g_PadStates, kPadPressedOffset, static_cast<bof3::u16>(pad_pressed() | kPadStart));
    }
    if (view.edit >= 0) {
        SND_SEPlay(kSeCommonBase + static_cast<bof3::u32>(view.edit));
    }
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

void Menu_UpdateBateStep(void) {
    g_MenuBateStepHandlers[g_MenuStep[kMenuStepOffset]]();
}

void Menu_BateStep0(void) {
    g_MenuStep[kMenuSubStepOffset] = 0u;
    g_MenuStep[kMenuStateOffset] = 0u;
    g_MenuStep[kMenuStepOffset] = static_cast<bof3::u8>(g_MenuBateMode + 2u);
}

void Menu_ResetPanels(void) {
    UI_PanelResetTasks();
    write_at<bof3::u16>(g_SysThreads, kThreadGameSubstateOffset,
                        static_cast<bof3::u16>(read_at<bof3::u16>(g_SysThreads, kThreadGameSubstateOffset) + 1u));
}

void Menu_UpdateBateStep2(void) {
    g_MenuBateStep2SubStepHandlers[g_MenuStep[kMenuSubStepOffset]]();
}

void Menu_UpdateBateStep2Sub0(void) {
    g_MenuBateStep2Sub0StepHandlers[g_MenuStep[kMenuStateOffset]]();
}

void Menu_StartFadeIn__emi_etc_bate_00(void) {
    UI_ModeSet(kBateArmorSlotMask);
    g_MenuStep[kMenuStateOffset] = static_cast<bof3::u8>(g_MenuStep[kMenuStateOffset] + 1u);
}

void Menu_BateOpenEquipPanels(void) {
    Menu_DrawClutStrip__emi_etc_bate_00(g_SaveData[kSaveWindowClutOffset]);
    if (window_effect_busy()) {
        return;
    }
    SND_SEPlay(kSeCommonBase + kSeOpenOffset);
    Menu_BateInitEquipPanels();
    g_ConfigSelect = kBateOpenWaitFrames;
    g_MenuStep[kMenuStateOffset] = static_cast<bof3::u8>(g_MenuStep[kMenuStateOffset] + 1u);
    std::memcpy(static_cast<void*>(g_SaveData + kSaveCharactersOffset + kCharWhelpIndex * kCharStride),
                static_cast<const void*>(g_BateBeydName), kCharNameLength);
}

void Menu_BateWaitPanelsOpen(void) {
    Menu_DrawClutStrip__emi_etc_bate_00(g_SaveData[kSaveWindowClutOffset]);
    g_ConfigSelect = static_cast<bof3::u8>(g_ConfigSelect - 1u);
    if (g_ConfigSelect == 0u) {
        write_at<bof3::i32>(g_BateEquipState, 0u, 0);
        write_at<bof3::i32>(g_BateEquipState, sizeof(bof3::i32), 1);
        write_at<bof3::i32>(g_BateEquipState, sizeof(bof3::i32) * 2u, 0);
        g_MenuStep[kMenuStateOffset] = 0u;
        g_InoculationState[0] = 0u;
        g_MenuStep[kMenuSubStepOffset] = static_cast<bof3::u8>(g_MenuStep[kMenuSubStepOffset] + 1u);
    }
}

void Menu_UpdateBateStep2Sub1(void) {
    g_MenuBateStep2Sub1StepHandlers[g_MenuStep[kMenuStateOffset]]();
    Menu_DrawClutStrip__emi_etc_bate_00(g_SaveData[kSaveWindowClutOffset]);
}

void Menu_BateSelectEquipSlot(void) {
    bof3::u8* const p0 = g_UIPanelTasks;
    bof3::u8* const p1 = g_UIPanelTasks + kPanelStride;
    bof3::u8* const p4 = g_UIPanelTasks + kBateCursorPanelIndex * kPanelStride;
    p4[kPanelActiveOffset] = 1u;
    write_at<bof3::i16>(p4, kPanelPosXOffset,
                        static_cast<bof3::i16>(read_at<bof3::i16>(p1, kPanelPosXOffset) + kBateCursorOffsetX));
    const auto cursor_y = static_cast<bof3::i16>(read_at<bof3::i16>(p1, kPanelPosYOffset) +
                                                 p1[kPanelSelCursorOffset] * kBateRowHeight + kBateCursorOffsetY);
    write_at<bof3::i16>(p4, kPanelPosYOffset, cursor_y);
    const bof3::i32 pressed = INPUT_GetRepeatedButtons(pad_pressed() & kPadDirectional) & (kPadUp | kPadDown);
    p1[kPanelSelSelectedOffset] = kBateSelUnset;
    p1[kPanelFlagsOffset] = 1u;
    if (pressed != 0) {
        SND_SEPlay(kSeCommonBase + kSeCursorOffset);
        p1[kPanelSelCursorOffset] = static_cast<bof3::u8>(p1[kPanelSelCursorOffset] ^ kBateArmorSlotMask);
    }
    p0[kPanelVarsOffset + 1u] = p1[kPanelSelCursorOffset];
    const bof3::usize char_base = kSaveCharactersOffset + kCharWhelpIndex * kCharStride;
    const bool is_armor = p1[kPanelSelCursorOffset] == kBateArmorSlotMask;
    const bof3::u8 item = g_SaveData[char_base + (is_armor ? kCharArmorOffset : kCharWeaponOffset)];
    write_at<bof3::u16>(g_UIPanelTasks, kBateDescMessageOffset, Item_GetDescription(is_armor ? 2 : 1, item));
    write_at<bof3::u16>(g_UIPanelTasks, kBatePromptMessageOffset, kBatePromptMessageId);
    if ((pad_pressed() & g_InputMasks[kInputSlotConfirm]) != 0u) {
        SND_SEPlay(kSeCommonBase + kSeConfirmOffset);
        p0[kPanelVarsOffset + 3u] = p0[kPanelVarsOffset + 2u];
        p1[kPanelSelSelectedOffset] = p1[kPanelSelCursorOffset];
        g_MenuStep[kMenuStateOffset] = static_cast<bof3::u8>(g_MenuStep[kMenuStateOffset] + 1u);
    } else if ((pad_pressed() & g_InputMasks[kInputSlotCancel]) != 0u) {
        SND_SEPlay(kSeCommonBase + kSeCancelOffset);
        SND_SEPlay(kSeCommonBase + kSeOpenOffset);
        for (bof3::usize i = 0u; i < kBateCursorPanelIndex; ++i) {
            g_UIPanelTasks[i * kPanelStride + kPanelStateOffset] = kPanelStateClose;
        }
        p4[kPanelActiveOffset] = 0u;
        g_UIPanelTasks[kShopCursorPanelIndex * kPanelStride + kPanelActiveOffset] = 0u;
        g_ConfigSelect = kBateCloseWaitFrames;
        g_MenuStep[kMenuStateOffset] = 0u;
        g_MenuStep[kMenuSubStepOffset] = static_cast<bof3::u8>(g_MenuStep[kMenuSubStepOffset] + 1u);
    }
}

void Shop_UpdateStep9(void) {
    g_ShopStep9SubStepHandlers[g_MenuStep[kMenuSubStepOffset]]();
}

void Shop_UpdateStep9Sub0(void) {
    g_ShopStep9Sub0StepHandlers[g_MenuStep[kMenuStateOffset]]();
}

void Shop_Step9Sub0Step0(void) {
    shop9_init_main_panels();
    g_ConfigSelect = kShopOpenWaitFrames;
    g_MenuStep[kMenuStateOffset] = static_cast<bof3::u8>(g_MenuStep[kMenuStateOffset] + 1u);
    SND_SEPlay(kSeCommonBase + kSeOpenOffset);
}

void Shop_Step9Sub0Step1(void) {
    g_ConfigSelect = static_cast<bof3::u8>(g_ConfigSelect - 1u);
    if (g_ConfigSelect == 0u) {
        g_MenuStep[kMenuStateOffset] = 0u;
        g_MenuStep[kMenuSubStepOffset] = static_cast<bof3::u8>(g_MenuStep[kMenuSubStepOffset] + 1u);
    }
}

void Shop_UpdateStep9Sub1(void) {
    g_ShopStep9Sub1StepHandlers[g_MenuStep[kMenuStateOffset]]();
}

void Shop_Step9Sub1Step0(void) {
    bof3::u8* const p1 = g_UIPanelTasks + kPanelStride;
    bof3::u8* const p21 = g_UIPanelTasks + kShopCursorPanelIndex * kPanelStride;
    write_at<bof3::u16>(g_UIPanelTasks, kShopHeaderMessageOffset, kShopListHeaderMessageId);
    p21[kPanelActiveOffset] = 1u;
    g_UIPanelTasks[8u * kPanelStride + kPanelRowsFirstOffset] = 0u;
    write_at<bof3::i16>(p21, kPanelPosXOffset,
                        static_cast<bof3::i16>(read_at<bof3::i16>(p1, kPanelPosXOffset) + kShopCursorOffsetX));
    const auto dy = static_cast<bof3::i16>((p1[kPanelRowsCursorOffset] - p1[kPanelRowsFirstOffset]) * kShopRowHeight +
                                           kShopCursorOffsetY);
    write_at<bof3::i16>(p21, kPanelPosYOffset, static_cast<bof3::i16>(read_at<bof3::i16>(p1, kPanelPosYOffset) + dy));
    const bof3::u16 pad = pad_pressed();
    const bof3::u8 old_row = p1[kPanelRowsCursorOffset];
    step_shop9_list_cursor(p1, INPUT_GetRepeatedButtons(pad & (kPadDirectional | kPadL1 | kPadR1)));
    if (old_row != p1[kPanelRowsCursorOffset]) {
        SND_SEPlay(kSeCommonBase);
    }
    if (p1[kPanelScrollOffset] != 0u) {
        return;
    }
    if ((pad & g_InputMasks[kInputSlotConfirm]) != 0u) {
        if (p1[kPanelFlagsOffset] != kBateSelUnset) {
            SND_SEPlay(kSeCommonBase + kSeConfirmOffset);
            SND_SEPlay(kSeCommonBase + kSeOpenOffset);
            shop9_init_detail_panels();
            p1[kPanelStateOffset] = kPanelStateHold;
            p21[kPanelActiveOffset] = 0u;
            g_ConfigSelect = kShopDetailWaitFrames;
            g_MenuStep[kMenuStateOffset] = static_cast<bof3::u8>(g_MenuStep[kMenuStateOffset] + 1u);
        } else {
            SND_SEPlay(kSeCommonBase + kSeErrorOffset);
        }
    } else if ((pad & g_InputMasks[kInputSlotCancel]) != 0u) {
        SND_SEPlay(kSeCommonBase + kSeCancelOffset);
        SND_SEPlay(kSeCommonBase + kSeOpenOffset);
        g_UIPanelTasks[kPanelStateOffset] = kPanelStateClose;
        p1[kPanelStateOffset] = kPanelStateClose;
        p21[kPanelActiveOffset] = 0u;
        g_ConfigSelect = kShopCloseWaitFrames;
        g_MenuStep[kMenuStateOffset] = 0u;
        g_MenuStep[kMenuSubStepOffset] = static_cast<bof3::u8>(g_MenuStep[kMenuSubStepOffset] + 1u);
    }
}

void Shop_Step9Sub1Step1(void) {
    bof3::u8* const p1 = g_UIPanelTasks + kPanelStride;
    write_at<bof3::u16>(g_UIPanelTasks, kShopHeaderMessageOffset,
                        static_cast<bof3::u16>(p1[kPanelFlagsOffset] + kShopDetailHeaderBase));
    p1[kPanelRowsMarkOffset] = p1[kPanelRowsCursorOffset];
    if (g_ConfigSelect != 0u) {
        g_ConfigSelect = static_cast<bof3::u8>(g_ConfigSelect - 1u);
        return;
    }
    if ((pad_pressed() & g_InputMasks[kInputSlotCancel]) != 0u) {
        SND_SEPlay(kSeCommonBase + kSeCancelOffset);
        SND_SEPlay(kSeCommonBase + kSeOpenOffset);
        p1[kPanelStateOffset] = kPanelStateOpen;
        g_UIPanelTasks[kShopDetailPanelIndex * kPanelStride + kPanelStateOffset] = kPanelStateClose;
        g_UIPanelTasks[kShopPricePanelIndex * kPanelStride + kPanelStateOffset] = kPanelStateClose;
        p1[kPanelRowsMarkOffset] = kShopRowsMarkHidden;
        g_ConfigSelect = kShopDetailWaitFrames;
        g_MenuStep[kMenuStateOffset] = static_cast<bof3::u8>(g_MenuStep[kMenuStateOffset] + 1u);
    }
}

void Shop_Step9Sub1Step2(void) {
    g_ConfigSelect = static_cast<bof3::u8>(g_ConfigSelect - 1u);
    if (g_ConfigSelect == 0u) {
        g_MenuStep[kMenuStateOffset] = static_cast<bof3::u8>(g_MenuStep[kMenuStateOffset] - 2u);
    }
}

void Shop_UpdateStep9Sub2(void) {
    g_ShopStep9Sub2StepHandlers[g_MenuStep[kMenuStateOffset]]();
}

void Shop_Step9Sub2Step0(void) {
    g_ConfigSelect = static_cast<bof3::u8>(g_ConfigSelect - 1u);
    if (g_ConfigSelect == 0u) {
        g_MenuStep[kMenuStateOffset] = static_cast<bof3::u8>(g_MenuStep[kMenuStateOffset] + 1u);
    }
}

void Shop_Step9Sub2Step1(void) {
    g_MenuStep[kMenuStateOffset] = static_cast<bof3::u8>(g_MenuStep[kMenuStateOffset] + 1u);
}

void Shop_Step9Sub2Step2(void) {
    g_MenuStep[kMenuStepOffset] = 1u;
    g_MenuStep[kMenuSubStepOffset] = 0u;
    g_MenuStep[kMenuStateOffset] = 0u;
}

void Shop_UpdatePanelMode(void) {
    g_ShopPanelModeHandlers[g_UIPanelCurrent[kPanelModeOffset]]();
}

void FairyCasino_HighLowEditBet(void) {
    auto zenny = read_at<bof3::u32>(g_SaveData, kSaveZennyOffset);
    commu::edit_casino_bet(&g_CasinoStake, &g_Commu02Selection, &g_Commu02Tick, &g_CommuSubSubStep__emi_etc_commu00_00,
                           g_CommuStep__emi_etc_commu00_00, g_CommuSubStep__emi_etc_commu00_00, &zenny, pad_pressed(),
                           g_InputMasks[7], g_InputMasks[8], get_scratch(), &INPUT_GetRepeatedButtons, &SND_SEPlay,
                           &FairyCasino_DrawZennyWindow, &FairyCasino_DrawValueWindow, &FairyCasino_DrawCellUnderline);
    write_at<bof3::u32>(g_SaveData, kSaveZennyOffset, zenny);
}

} // extern "C"
