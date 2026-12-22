#include <bof3/domain/menu/ability_use.hpp>
#include <bof3/domain/menu/camp_cards.hpp>
#include <bof3/domain/menu/shop_list_cursor.hpp>

#include <cstring>

namespace {

using bof3::domain::StepCallback;
using namespace bof3::domain;
using namespace bof3::domain::menu;

constexpr bof3::usize kThreadWindowBusyOffset = 0x120u;
constexpr bof3::usize kMenuStepOffset = 0x00u;
constexpr bof3::usize kMenuSubStepOffset = 0x01u;
constexpr bof3::usize kMenuStateOffset = 0x02u;
constexpr bof3::usize kPadPressedOffset = 0x04u;
constexpr bof3::usize kThreadGameSubstateOffset = 0x62u;
constexpr bof3::usize kInputSlotConfirm = 7u;
constexpr bof3::usize kInputSlotCancel = 8u;
constexpr bof3::u32 kCharNameLength = 5u;
constexpr bof3::u8 kPanelStateClose = 1u;
constexpr bof3::usize kShopCursorPanelIndex = 21u;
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
constexpr bof3::u8 kBateOpenWaitFrames = 4u;
constexpr bof3::u8 kBateCloseWaitFrames = 5u;

extern "C" {
bof3::i32 INPUT_GetRepeatedButtons(bof3::i32 mask);
void SND_SEPlay(bof3::u32 se_id);
void UI_ModeSet(bof3::u32 mode);
void UI_PanelResetTasks(void);
void Menu_DrawClutStrip__emi_etc_bate_00(bof3::i32 clut);
void Menu_BateInitEquipPanels(void);
bof3::u16 Item_GetDescription(bof3::i32 category, bof3::u8 item);
void Menu_RunBateStep3Sub0(void);
void Menu_BateStatsCount(void);
void Menu_BateStatsEnd(void);

extern bof3::u8 g_SaveData[];
extern bof3::u8 g_PadStates[];
extern bof3::u16 g_InputMasks[];
extern bof3::u8 g_SysThreads[];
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
} // extern "C"

bof3::u16 pad_pressed() noexcept {
    return read_at<bof3::u16>(g_PadStates, kPadPressedOffset);
}

bool window_effect_busy() noexcept {
    return read_at<bof3::u16>(g_SysThreads, kThreadWindowBusyOffset) != 0u;
}

} // namespace

extern "C" {

extern const StepCallback g_MenuBateStep3StepHandlers[3] = {
    &Menu_RunBateStep3Sub0,
    &Menu_BateStatsCount,
    &Menu_BateStatsEnd,
};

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

} // extern "C"
