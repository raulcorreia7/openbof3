#include <bof3/domain/ui/choice_motion.hpp>
#include <bof3/domain/ui/message_script_draw.hpp>
#include <bof3/domain/ui/message_script_run.hpp>

namespace {

namespace ui = bof3::domain::ui;

constexpr bof3::u32 kTextArenaBaseAddr = 0x80010000u;
constexpr bof3::usize kSaveMessageSpeedOffset = 0x78u;
constexpr bof3::usize kSaveCharNamesOffset = 0x8Fu;
constexpr bof3::usize kGameLeaderCharIdOffset = 0x89u;

static_assert(ui::kMsgTextXOffset == 0x2Cu);

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void UI_TextDraw(bof3::i32 x, bof3::i32 y, bof3::i32 color, bof3::i32 max_len, bof3::u8* text);
void UI_TextDrawGlyph(bof3::i32 color, bof3::u8* text);
void SND_SEPlay(bof3::i32 id);

extern bof3::u8 g_UIMessageState[];
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_Game[];
extern bof3::u8 g_TextVariables[];
extern const bof3::u8 g_CharSlot[];
extern const ui::ChoiceMotionEntry g_UIMessageChoiceMotions[];
extern const bof3::u8 g_UIMessageSpeedDelays[];
extern bof3::u8 g_PadStates[];
extern const bof3::u16 g_InputMasks[];
} // extern "C"

const bof3::u8* resolve_link_base(bof3::u8 index) noexcept {
    const auto link_off = ui::read_at<bof3::u32>(static_cast<const bof3::u8*>(psx_host_ptr(kTextArenaBaseAddr)), 4u);
    const auto* base = static_cast<const bof3::u8*>(psx_host_ptr(kTextArenaBaseAddr + link_off));
    const auto rel = ui::read_at<bof3::u16>(base, static_cast<bof3::usize>(index) * 2u);
    return base + rel;
}

const bof3::u8* resolve_link_root(bof3::u8) noexcept {
    const auto link_off = ui::read_at<bof3::u32>(static_cast<const bof3::u8*>(psx_host_ptr(kTextArenaBaseAddr)), 4u);
    return static_cast<const bof3::u8*>(psx_host_ptr(kTextArenaBaseAddr + link_off));
}

void draw_glyph_adapter(bof3::i32 color, const bof3::u8* text) {
    UI_TextDrawGlyph(color, const_cast<bof3::u8*>(text));
}

void draw_text_adapter(bof3::i32 x, bof3::i32 y, bof3::i32 color, bof3::i32 max_len, const bof3::u8* text) {
    UI_TextDraw(x, y, color, max_len, const_cast<bof3::u8*>(text));
}

} // namespace

extern "C" {

void UI_MessageChoiceRampBegin(void) {
    ui::begin_choice_ramp(g_UIMessageState);
}

void UI_MessageChoiceRampStep(void) {
    auto channel = ui::read_at<bof3::u16>(g_UIMessageState, ui::kMsgFlagsOffset);
    ui::step_choice_ramp(g_UIMessageState, &channel);
    ui::write_at<bof3::u16>(g_UIMessageState, ui::kMsgFlagsOffset, channel);
}

void UI_MessageChoiceRampUpdate(void) {
    auto channel = ui::read_at<bof3::u16>(g_UIMessageState, ui::kMsgFlagsOffset);
    ui::update_choice_ramp(g_UIMessageState, &channel);
    ui::write_at<bof3::u16>(g_UIMessageState, ui::kMsgFlagsOffset, channel);
}

void UI_MessageChoiceBob(void) {
    auto bob = ui::read_at<bof3::i8>(g_UIMessageState, ui::kMsgChoiceBobOffset);
    auto blink = g_UIMessageState[ui::kMsgChoiceBlinkOffset];
    ui::step_choice_bob(g_UIMessageState, &bob, &blink);
    ui::write_at<bof3::i8>(g_UIMessageState, ui::kMsgChoiceBobOffset, bob);
    g_UIMessageState[ui::kMsgChoiceBlinkOffset] = blink;
}

void UI_MessageChoiceShiftBegin(void) {
    ui::begin_choice_shift(g_UIMessageState);
}

void UI_MessageChoiceShiftStep(void) {
    auto blink = g_UIMessageState[ui::kMsgChoiceBlinkOffset];
    ui::step_choice_shift(g_UIMessageState, &blink);
    g_UIMessageState[ui::kMsgChoiceBlinkOffset] = blink;
}

void UI_MessageChoiceShiftUpdate(void) {
    auto blink = g_UIMessageState[ui::kMsgChoiceBlinkOffset];
    ui::update_choice_shift(g_UIMessageState, &blink);
    g_UIMessageState[ui::kMsgChoiceBlinkOffset] = blink;
}

void UI_MessageDrawScript(void) {
    const ui::MessageDrawContext ctx{
        .msg = g_UIMessageState,
        .text_vars = g_TextVariables,
        .char_names = g_SaveData + kSaveCharNamesOffset,
        .leader_char_id = g_Game[kGameLeaderCharIdOffset],
        .char_slot = g_CharSlot,
        .resolve_link = &resolve_link_base,
        .draw_glyph = &draw_glyph_adapter,
        .draw_text = &draw_text_adapter,
    };
    ui::draw_message_script(ctx);
}

void UI_MessageRunScript(void) {
    const ui::MessageRunContext ctx{
        .msg = g_UIMessageState,
        .text_vars = g_TextVariables,
        .char_names = g_SaveData + kSaveCharNamesOffset,
        .leader_char_id = g_Game[kGameLeaderCharIdOffset],
        .char_slot = g_CharSlot,
        .resolve_link = &resolve_link_root,
        .choice_motions = g_UIMessageChoiceMotions,
        .speed_delays = g_UIMessageSpeedDelays,
        .message_speed = g_SaveData[kSaveMessageSpeedOffset],
        .pad_held = ui::read_at<bof3::u16>(g_PadStates, 0u),
        .speed_up_mask = g_InputMasks[0],
        .play_se = &SND_SEPlay,
    };
    ui::run_message_script(ctx);
}

} // extern "C"
