#include <bof3/domain/menu/camp_cards.hpp>
#include <bof3/domain/menu/shop_list_cursor.hpp>

namespace {

using bof3::domain::StepCallback;
using namespace bof3::domain;
using namespace bof3::domain::menu;

constexpr bof3::usize kMenuStepOffset = 0x00u;
constexpr bof3::usize kMenuSubStepOffset = 0x01u;
constexpr bof3::usize kMenuStateOffset = 0x02u;
constexpr bof3::usize kPadPressedOffset = 0x04u;
constexpr bof3::usize kInputSlotConfirm = 7u;
constexpr bof3::usize kInputSlotCancel = 8u;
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
constexpr bof3::u8 kShopSelUnset = 0xFFu;
constexpr bof3::u32 kSeOpenOffset = 2u;
constexpr bof3::u32 kSeConfirmOffset = 3u;
constexpr bof3::u32 kSeCancelOffset = 6u;
constexpr bof3::u32 kSeErrorOffset = 7u;
constexpr bof3::u8 kShopOpenWaitFrames = 6u;
constexpr bof3::u8 kShopDetailWaitFrames = 8u;
constexpr bof3::u8 kShopCloseWaitFrames = 0x0Au;

extern "C" {
bof3::i32 INPUT_GetRepeatedButtons(bof3::i32 mask);
void SND_SEPlay(bof3::u32 se_id);
void Shop_UpdateStep9(void);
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

extern bof3::u8 g_PadStates[];
extern bof3::u16 g_InputMasks[];
extern bof3::u8 g_MenuStep[];
extern bof3::u8 g_ConfigSelect;
extern bof3::u8 g_UIPanelTasks[];
extern bof3::u8* g_UIPanelCurrent;
extern const StepCallback g_ShopStep9SubStepHandlers[];
extern const StepCallback g_ShopStep9Sub0StepHandlers[];
extern const StepCallback g_ShopStep9Sub1StepHandlers[];
extern const StepCallback g_ShopStep9Sub2StepHandlers[];
extern const StepCallback g_ShopPanelModeHandlers[];
} // extern "C"

bof3::u16 pad_pressed() noexcept {
    return read_at<bof3::u16>(g_PadStates, kPadPressedOffset);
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
    if (--g_ConfigSelect == 0u) {
        g_MenuStep[kMenuStateOffset] = 0u;
        ++g_MenuStep[kMenuSubStepOffset];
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
    if (old_row != p1[kPanelRowsCursorOffset]) SND_SEPlay(kSeCommonBase);
    if (p1[kPanelScrollOffset] != 0u) return;
    if ((pad & g_InputMasks[kInputSlotConfirm]) != 0u) {
        if (p1[kPanelFlagsOffset] != kShopSelUnset) {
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
    if (--g_ConfigSelect == 0u) g_MenuStep[kMenuStateOffset] = static_cast<bof3::u8>(g_MenuStep[kMenuStateOffset] - 2u);
}

void Shop_UpdateStep9Sub2(void) {
    g_ShopStep9Sub2StepHandlers[g_MenuStep[kMenuStateOffset]]();
}

void Shop_Step9Sub2Step0(void) {
    if (--g_ConfigSelect == 0u) ++g_MenuStep[kMenuStateOffset];
}

void Shop_Step9Sub2Step1(void) {
    ++g_MenuStep[kMenuStateOffset];
}

void Shop_Step9Sub2Step2(void) {
    g_MenuStep[kMenuStepOffset] = 1u;
    g_MenuStep[kMenuSubStepOffset] = 0u;
    g_MenuStep[kMenuStateOffset] = 0u;
}

void Shop_UpdatePanelMode(void) {
    g_ShopPanelModeHandlers[g_UIPanelCurrent[kPanelModeOffset]]();
}

} // extern "C"
