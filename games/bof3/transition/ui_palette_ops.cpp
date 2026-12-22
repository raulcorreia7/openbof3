#include <bof3/ui_palette_ops.hpp>

#include "session_scene_frame.h"

namespace {

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kScratchSelfOffset = 0x48u;

static_assert(kScratchSelfOffset == 0x48u);
static_assert(bof3::ui_palette_ops::kMenuPanelStride == 0x28u);
static_assert(bof3::ui_palette_ops::kPaletteFadeStride == 0x10u);
static_assert(bof3::ui_palette_ops::kPaletteAnimStride == 0x20u);

extern "C" {
void* psx_host_ptr(bof3::u32 address);
bof3::i32 INPUT_GetRepeatedButtons(bof3::u16 pressed);
void UI_MessageDrawWaitMarker(bof3::i16 x, bof3::i16 y);
void UI_MessageStartRequest(void);
bof3::u8* UI_TextDrawAt(bof3::i32 x, bof3::i32 y, bof3::u8* text);
void UI_CursorDraw(bof3::u16 x, bof3::u16 y, bof3::i32 unused);
int LoadImage(void* rect, bof3::u32* data);
bof3::u8 GFX_PaletteFindFreeCell(bof3::u8 mode);
bof3::u8 GFX_PaletteFindCell(bof3::u8 value);

extern bof3::u8 g_UIMessageState[];
extern bof3::u8 g_UIPanelTasks[];
extern bof3::u8* g_UIPanelCurrent;
extern bof3::u8 g_PadStates[];
extern const bof3::u16 g_InputMasks[];
extern const bof3::u8 g_UIPresetRowLayouts[];
extern const bof3::u16 g_AnswerMessages[];
extern bof3::i8 g_InoculationState[];
extern bof3::u8 g_GfxPalettePending;
extern bof3::u8 g_PaletteFades[];
extern bof3::u8 g_PaletteCells[];
extern bof3::u8 g_PaletteAnimations[];
} // extern "C"

bof3::u8* scratchpad() noexcept {
    return static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
}

bof3::u8* get_self() noexcept {
    bof3::u8* ptr = nullptr;
    std::memcpy(static_cast<void*>(&ptr), scratchpad() + kScratchSelfOffset, sizeof(ptr));
    return ptr;
}

void load_image_adapter(void* rect, bof3::u32* data) {
    (void)LoadImage(rect, data);
}

bof3::u8 mark_cells_adapter(bof3::u8 mode, bof3::u8 value, bof3::u8 search) {
    return bof3::ui_palette_ops::palette_mark_cells(g_PaletteCells, scratchpad(), mode, value, search,
                                                    &GFX_PaletteFindFreeCell, &GFX_PaletteFindCell);
}

void answer_delay(bof3::u8 row, bof3::u8 delay0, bof3::u8 delay1) noexcept {
    bof3::ui_palette_ops::message_answer_set_delay(g_UIMessageState, g_AnswerMessages,
                                                   session_scene_frame()->variables.bytes, row, delay0, delay1);
}

void answer_plain(bof3::u8 row) noexcept {
    bof3::ui_palette_ops::message_answer_set(g_UIMessageState, g_AnswerMessages, row);
}

} // namespace

extern "C" {

void UI_MessageScrollChoice(void) {
    const auto pressed = bof3::ui_palette_ops::read_at<bof3::u16>(g_PadStates, bof3::ui_palette_ops::kPadPressedOffset);
    bof3::ui_palette_ops::message_scroll_choice(
        g_UIMessageState, pressed, g_InputMasks[bof3::ui_palette_ops::kMenuInputConfirm], &INPUT_GetRepeatedButtons);
}

void UI_MessageUpdateChoiceInput(void) {
    const auto pressed = bof3::ui_palette_ops::read_at<bof3::u16>(g_PadStates, bof3::ui_palette_ops::kPadPressedOffset);
    bof3::ui_palette_ops::message_update_choice_input(
        g_UIMessageState, g_UIPanelTasks, pressed, g_InputMasks[bof3::ui_palette_ops::kMenuInputCancel],
        g_InputMasks[bof3::ui_palette_ops::kMenuInputConfirm], &INPUT_GetRepeatedButtons);
}

void UI_MessageWaitInput(void) {
    const auto pressed = bof3::ui_palette_ops::read_at<bof3::u16>(g_PadStates, bof3::ui_palette_ops::kPadPressedOffset);
    bof3::ui_palette_ops::message_wait_input(g_UIMessageState, pressed,
                                             g_UIPanelTasks + bof3::ui_palette_ops::kBattleOwnerOffset,
                                             &UI_MessageDrawWaitMarker);
}

void UI_MessagePhaseEnd(void) {
    bof3::ui_palette_ops::message_phase_end(g_UIMessageState, &UI_MessageStartRequest);
}

void UI_MessageUpdatePage(void) {
    if (bof3::ui_palette_ops::read_at<bof3::u8>(g_UIMessageState, bof3::ui_palette_ops::kMsgStepOffset) == 0u) {
        UI_MessageWaitInput();
    } else {
        UI_MessagePhaseEnd();
    }
}

void UI_MessageLayoutChoicePanel(void) {
    bof3::ui_palette_ops::message_layout_choice_panel(g_UIMessageState, g_UIPanelCurrent);
}

void UI_MessageDrawPresetRows(void) {
    bof3::ui_palette_ops::message_draw_preset_rows(g_UIMessageState, g_UIPanelCurrent, g_UIPresetRowLayouts,
                                                   &UI_TextDrawAt);
}

void UI_MessageDrawTextRows(void) {
    bof3::ui_palette_ops::message_draw_text_rows(g_UIMessageState, &UI_TextDrawAt);
}

void UI_MessageDrawPresetCursor(void) {
    bof3::ui_palette_ops::message_draw_preset_cursor(g_UIMessageState, g_UIPanelCurrent, g_UIPresetRowLayouts + 2u,
                                                     &UI_CursorDraw);
}

void UI_MessageDrawChoiceCursor(void) {
    bof3::ui_palette_ops::message_draw_choice_cursor(g_UIMessageState, g_UIPanelCurrent, &UI_CursorDraw);
}

void UI_MessageAnswerSet0(void) {
    bof3::ui_palette_ops::message_answer_set_yes_no(g_UIMessageState, g_AnswerMessages, &g_InoculationState[5]);
}

void UI_MessageAnswerSet1(void) {
    answer_delay(2u, 0x1Eu, 0x28u);
}
void UI_MessageAnswerSet2(void) {
    answer_delay(4u, 0x1Eu, 0x32u);
}
void UI_MessageAnswerSet3(void) {
    answer_delay(6u, 0x3Cu, 0x46u);
}
void UI_MessageAnswerSet4(void) {
    answer_delay(8u, 0x1Eu, 0x32u);
}
void UI_MessageAnswerSet5(void) {
    answer_plain(10u);
}
void UI_MessageAnswerSet6(void) {
    answer_plain(12u);
}
void UI_MessageAnswerSet7(void) {
    answer_plain(14u);
}
void UI_MessageAnswerSet8(void) {
    answer_plain(16u);
}
void UI_MessageAnswerSet9(void) {
    answer_plain(18u);
}
void UI_MessageAnswerSet10(void) {
    answer_plain(20u);
}
void UI_MessageAnswerSet11(void) {
    answer_plain(22u);
}
void UI_MessageAnswerSet12(void) {
    answer_plain(24u);
}
void UI_MessageAnswerSet13(void) {
    answer_plain(26u);
}
void UI_MessageAnswerSet14(void) {
    answer_plain(28u);
}
void UI_MessageAnswerSet15(void) {
    answer_plain(30u);
}

void GFX_PaletteLoad(bof3::u8* dest, bof3::i32 field) {
    bof3::ui_palette_ops::palette_load_actor(get_self(), dest, field, g_GfxPalettePending);
}

void GFX_PaletteUpload(void) {
    bof3::ui_palette_ops::palette_upload(g_GfxPalettePending, &psx_host_ptr, &load_image_adapter);
}

void GFX_PaletteReset(void) {
    bof3::ui_palette_ops::palette_reset(&psx_host_ptr);
}

void GFX_PaletteCopy(bof3::i32 slot) {
    bof3::ui_palette_ops::palette_copy(slot, g_GfxPalettePending, &psx_host_ptr);
}

void GFX_PaletteResetFades(void) {
    bof3::ui_palette_ops::palette_reset_fades(g_PaletteFades, g_PaletteCells);
}

void GFX_PaletteFreeSlot(bof3::i32 slot) {
    bof3::ui_palette_ops::palette_free_slot(g_PaletteAnimations, slot);
}

void GFX_PaletteFreeSlotOwner(void* owner) {
    bof3::ui_palette_ops::palette_free_slot_owner(g_PaletteAnimations, owner);
}

void GFX_PaletteFreeAllSlots(void) {
    bof3::ui_palette_ops::palette_free_all_slots(g_PaletteAnimations);
}

bof3::i32 GFX_PaletteAllocFade(void* owner, bof3::i32 red, bof3::i32 green, bof3::i32 blue, bof3::i32 fade_flags) {
    return bof3::ui_palette_ops::palette_alloc_fade(g_PaletteFades, static_cast<bof3::u8*>(owner), red, green, blue,
                                                    fade_flags, &mark_cells_adapter);
}

void GFX_PaletteFreeFade(bof3::u8 index) {
    bof3::ui_palette_ops::palette_free_fade(g_PaletteFades, index, &mark_cells_adapter);
}

void GFX_PaletteFreeFadeTarget(void* owner) {
    bof3::ui_palette_ops::palette_free_fade_target(g_PaletteFades, owner, &mark_cells_adapter);
}

bof3::u8 GFX_PaletteMarkCells(bof3::u8 mode, bof3::u8 value, bof3::u8 search) {
    return mark_cells_adapter(mode, value, search);
}

} // extern "C"
