#include <bof3/domain/ui/choice_motion.hpp>
#include <bof3/domain/ui/item_list_panel.hpp>
#include <bof3/domain/ui/message_script_draw.hpp>
#include <bof3/domain/ui/message_script_run.hpp>
#include <bof3/domain/ui/palette.hpp>
#include <bof3/domain/ui/panel_motion.hpp>
#include <bof3/domain/ui/window_primitives.hpp>

#include <cstdio>

namespace {

namespace ui = bof3::domain::ui;

constexpr bof3::u32 kTextArenaBaseAddr = 0x80010000u;
constexpr bof3::usize kAreaPaletteWindowBaseOffset = 0x208u;
constexpr bof3::usize kSaveMessageSpeedOffset = 0x78u;
constexpr bof3::usize kSaveWindowStyleOffset = 0x7Au;
constexpr bof3::usize kSaveCharNamesOffset = 0x8Fu;
constexpr bof3::usize kSavePartyFieldOrderOffset = 0x682u;
constexpr bof3::usize kGameLeaderCharIdOffset = 0x89u;

static_assert(ui::kMsgTextXOffset == 0x2Cu);
static_assert(ui::kPanelItemTableOffset == 0x20u);

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void CatPrim(void* p0, void* p1);
void SetLineF2(void* p);
void SetLineF4(void* p);
void SetPolyF4(void* p);
void SetPolyFT4(void* p);
void SetPolyGT4(void* p);
void SetSprt(void* p);
void SetSprt8(void* p);
void SetTile(void* p);
void SetDrawMode(void* p, bof3::i32 dfe, bof3::i32 dtd, bof3::i32 tpage, void* tw);
void UI_TextDraw(bof3::i32 x, bof3::i32 y, bof3::i32 color, bof3::i32 max_len, bof3::u8* text);
void UI_TextDrawGlyph(bof3::i32 color, bof3::u8* text);
void UI_TextDrawGlyphString(bof3::i32 x, bof3::i32 y, bof3::i32 color, const bof3::u8* text);
bof3::i32 Game_ReadCommand(bof3::u8* data);
bof3::u8 Item_GetIcon(bof3::u8 category, bof3::u8 item_id);
bof3::u8* Item_GetRecord(bof3::i32 category, bof3::i32 item_id);
bof3::i32 Item_PassesTest(bof3::u8 type, bof3::u8 char_id, bof3::u8 group, bof3::u8 item_id);
bof3::i32 Item_CountHeld(bof3::u8 group);
bof3::u8 UI_ScrollList(bof3::u8* first, bof3::u8* row, bof3::u8* count, bof3::u8* scroll);
bof3::u8* UI_MessageGetText(bof3::u32 id);
void UI_SpriteDraw(bof3::i16 x, bof3::i16 y, bof3::u8 id, bof3::u8 page);
void UI_SpriteDrawRun(bof3::i16 x, bof3::i16 y, const void* run, bof3::u8 page);
void SND_SEPlay(bof3::i32 id);
// NOLINTBEGIN(bugprone-reserved-identifier)
void func_801D7AD0__emi_etc_game_00(bof3::u8* panel);
void func_801D5634__emi_etc_game_00(bof3::i32 mode, bof3::i16 x, bof3::i16 y, bof3::u8* table, bof3::u8 flags,
                                    bof3::u8* panel);
void func_801D50E8__emi_etc_game_00(bof3::i16 x, bof3::i16 y, bof3::i16 w, bof3::i16 h, bof3::i32 style);
// NOLINTEND(bugprone-reserved-identifier)

extern bof3::u8* g_GfxPrimCursor;
extern bof3::u8 g_GfxBufferIndex;
extern bof3::u8* g_GfxOTHeads[];
extern bof3::u8 g_UIMessageState[];
extern bof3::u8* g_UIPanelCurrent;
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_Game[];
extern bof3::u8 g_TextVariables[];
extern const bof3::u8 g_CharSlot[];
extern const ui::ChoiceMotionEntry g_UIMessageChoiceMotions[];
extern const bof3::u8 g_UIMessageSpeedDelays[];
extern bof3::u8 g_PadStates[];
extern const bof3::u16 g_InputMasks[];
extern bof3::u8 g_UITextFormatBuffer[];
extern const char g_UIListCountFormat[];
extern const char g_UIListAbilityRowFormat[];
extern const char g_ItemCapacityFormat[];
extern const bof3::u8 s_ItemSpriteIds[];
extern const bof3::u8 s_ItemIconIds[];
extern bof3::u8* g_ItemCategoryIds[];
extern const bof3::u8* g_ItemCategoryCounts[];
extern bof3::u8* g_ItemCategoryLabelPointers[];
extern const bof3::u8 s_MenuLine1Run[];
extern const bof3::u8 s_MenuLine1FlagRun[];
extern const bof3::u8 s_MenuLine2Run[];
extern const bof3::u8 s_MenuLine2FlagRun[];
extern bof3::i8 g_InoculationState[];
extern const ui::VoidCallback g_MenuOptionStepHandlers[];
extern const ui::VoidCallback g_MenuActionStepHandlers[];
extern const ui::VoidCallback g_UIPanelTaskStepHandlers[];
} // extern "C"

void add_draw_mode_adapter(bof3::i32 tpage) {
    SetDrawMode(g_GfxPrimCursor, 0, 0, tpage, nullptr);
    auto* arena_end = static_cast<bof3::u8*>(
        psx_host_ptr(bof3::gfx_ui_ops::kPrimArenaBase +
                     static_cast<bof3::u32>(g_GfxBufferIndex) * bof3::gfx_ui_ops::kPrimBufferStride));
    bof3::u8* const prim = g_GfxPrimCursor;
    if (prim + bof3::gfx_ui_ops::kPrimSizeDrMode < arena_end) {
        CatPrim(g_GfxOTHeads[bof3::gfx_ui_ops::kGfxLayerUi], prim);
        g_GfxOTHeads[bof3::gfx_ui_ops::kGfxLayerUi] = prim;
        g_GfxPrimCursor = prim + bof3::gfx_ui_ops::kPrimSizeDrMode;
    }
}

ui::PrimOps make_prim_ops() noexcept {
    auto* arena_end = static_cast<bof3::u8*>(
        psx_host_ptr(bof3::gfx_ui_ops::kPrimArenaBase +
                     static_cast<bof3::u32>(g_GfxBufferIndex) * bof3::gfx_ui_ops::kPrimBufferStride));
    return ui::PrimOps{
        .cursor = &g_GfxPrimCursor,
        .arena_end = arena_end,
        .ot_heads = g_GfxOTHeads,
        .cat_prim = &CatPrim,
        .add_draw_mode = &add_draw_mode_adapter,
        .add_layer_draw_mode = nullptr,
        .set_line_f2 = &SetLineF2,
        .set_line_f4 = &SetLineF4,
        .set_poly_f4 = &SetPolyF4,
        .set_poly_ft4 = &SetPolyFT4,
        .set_poly_gt4 = &SetPolyGT4,
        .set_sprt = &SetSprt,
        .set_tile = &SetTile,
        .set_draw_mode = [](void* prim, bof3::i32 dfe, bof3::i32 dtd, bof3::i32 tpage,
                            const ui::Rect16* tw) { SetDrawMode(prim, dfe, dtd, tpage, const_cast<ui::Rect16*>(tw)); },
        .clear_image = nullptr,
        .load_image = nullptr,
    };
}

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

bof3::i32 read_cmd_adapter(const bof3::u8* text) {
    return Game_ReadCommand(const_cast<bof3::u8*>(text));
}

void format_cap_adapter(bof3::u8* dst, const char* fmt, bof3::i32 held, bof3::i32 cap) {
    (void)std::sprintf(reinterpret_cast<char*>(dst), fmt, held, cap);
}

bof3::u16 window_style_color() noexcept {
    const auto* arena = static_cast<const bof3::u8*>(psx_host_ptr(ui::kAreaPaletteArenaAddr));
    const auto style = static_cast<bof3::usize>(g_SaveData[kSaveWindowStyleOffset]);
    return ui::read_at<bof3::u16>(arena, kAreaPaletteWindowBaseOffset + ((style << 6) | 0x20u));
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

void UI_ListDrawItemRow(bof3::i16 record_x, bof3::i32 record_y, bof3::u8 text_shade, bof3::u8 category,
                        bof3::i32 item_id, bof3::i32 quantity, bof3::i32 sprite_flag) {
    const auto icon = Item_GetIcon(category, static_cast<bof3::u8>(item_id));
    const auto row = record_y + 2;
    const bof3::i16 sprite_x = record_x;
    const bof3::i32 dimmed = sprite_flag;
    ui::draw_ui_icon(make_prim_ops(), &SetSprt8, sprite_x, row & 0xFFFF, s_ItemSpriteIds[icon], dimmed);
    bof3::u8* entry = Item_GetRecord(category, static_cast<bof3::u8>(item_id));
    UI_TextDraw(record_x + 10, record_y, text_shade, Game_ReadCommand(entry) & 0xFF, entry);
    const auto count = static_cast<bof3::u32>(static_cast<bof3::u8>(quantity));
    if (count >= 2u) {
        (void)std::sprintf(reinterpret_cast<char*>(g_UITextFormatBuffer), g_UIListCountFormat, count);
        UI_TextDrawGlyphString(record_x + 109, row, text_shade, g_UITextFormatBuffer);
    }
}

void UI_ListDrawAbilityRow(bof3::i32 x, bof3::i32 y, bof3::u8 shade, bof3::u8 element, bof3::u8* name, bof3::u8 cost,
                           bof3::u8 flags) {
    const auto y2 = y + 2;
    ui::draw_ui_icon(make_prim_ops(), &SetSprt8, x & 0xFFFF, y2 & 0xFFFF, s_ItemIconIds[element], flags);
    UI_TextDraw(x + 10, y, shade, Game_ReadCommand(name) & 0xFF, name);
    (void)std::sprintf(reinterpret_cast<char*>(g_UITextFormatBuffer), g_UIListAbilityRowFormat, cost);
    UI_TextDrawGlyphString(x + 109, y2, shade, g_UITextFormatBuffer);
}

void UI_ListDrawScrollbar(bof3::u8* marks, bof3::u8 thumb_top, bof3::i16 x, bof3::i16 y, bof3::u8 thumb_size,
                          bof3::u8 total, bof3::u8 track_size) {
    ui::draw_list_scrollbar(make_prim_ops(), marks, thumb_top, x, y, thumb_size, total, track_size);
}

void UI_PanelUpdateOption(void) {
    g_MenuOptionStepHandlers[g_UIPanelCurrent[ui::kPanelStateOffset]]();
    func_801D7AD0__emi_etc_game_00(g_UIPanelCurrent);
}

void UI_PanelSlideOutOption(void) {
    ui::advance_panel_coord(g_UIPanelCurrent, ui::kPanelPosXOffset, ui::kPanelStepX, ui::kScreenWidth);
}

void UI_PanelSlideLeft(void) {
    ui::slide_panel_left(g_UIPanelCurrent);
}

void UI_PanelUpdateAction(void) {
    g_MenuActionStepHandlers[g_UIPanelCurrent[ui::kPanelStateOffset]]();
    const auto px = ui::read_at<bof3::i16>(g_UIPanelCurrent, ui::kPanelPosXOffset);
    const auto py = ui::read_at<bof3::i16>(g_UIPanelCurrent, ui::kPanelPosYOffset);
    auto* table = ui::read_at<bof3::u8*>(g_UIPanelCurrent, ui::kPanelItemTableOffset);
    func_801D5634__emi_etc_game_00(7, px, py, table, g_UIPanelCurrent[ui::kPanelFlagsOffset], g_UIPanelCurrent);
}

void UI_PanelSlideOutAction(void) {
    ui::retreat_panel_coord(g_UIPanelCurrent, ui::kPanelPosXOffset, ui::kPanelStepX, ui::kPanelFloorX);
}

void UI_PanelSetPosX(void) {
    ui::advance_panel_coord(g_UIPanelCurrent, ui::kPanelPosXOffset, ui::kPanelStepX, 17);
}

void UI_PanelUpdateTask(void) {
    g_UIPanelTaskStepHandlers[g_UIPanelCurrent[ui::kPanelStateOffset]]();
    const auto px = ui::read_at<bof3::i16>(g_UIPanelCurrent, ui::kPanelPosXOffset);
    const auto py = ui::read_at<bof3::i16>(g_UIPanelCurrent, ui::kPanelPosYOffset);
    const auto w = ui::read_at<bof3::i16>(g_UIPanelCurrent, ui::kPanelMsgWOffset);
    func_801D50E8__emi_etc_game_00(px, py, w, 0x13,
                                   static_cast<bof3::i32>(static_cast<bof3::i8>(g_SaveData[kSaveWindowStyleOffset])));
    const auto msg_id = ui::read_at<bof3::i16>(g_UIPanelCurrent, ui::kPanelMsgIdOffset);
    if (msg_id != 0) {
        UI_TextDraw(px + 7, py + 3, 0, 0xFF, UI_MessageGetText(static_cast<bof3::u16>(msg_id)));
    }
}

void UI_PanelSlideOutTask(void) {
    ui::retreat_panel_coord(g_UIPanelCurrent, ui::kPanelPosYOffset, ui::kPanelStepY, ui::kPanelHiddenY);
}

void UI_PanelSlideInTaskTop(void) {
    ui::advance_panel_coord(g_UIPanelCurrent, ui::kPanelPosYOffset, ui::kPanelStepY, 16);
}

void UI_PanelSlideInTaskLow(void) {
    ui::advance_panel_coord(g_UIPanelCurrent, ui::kPanelPosYOffset, ui::kPanelStepY, 40);
}

void UI_WindowDraw(bof3::u16 x, bof3::u16 y, bof3::u16 width, bof3::u16 height, bof3::i32 frame_flags,
                   bof3::u8 palette) {
    ui::draw_window(make_prim_ops(), x, y, width, height, frame_flags, palette);
}

void UI_GlyphDraw(bof3::i32 sprite_x, bof3::i32 sprite_y, bof3::i32 texture_index, bof3::i32 dimmed) {
    ui::draw_ui_glyph(make_prim_ops(), &SetSprt8, sprite_x, sprite_y, texture_index, dimmed);
}

void UI_IconDraw(bof3::i32 sprite_x, bof3::i32 sprite_y, bof3::i32 icon_id, bof3::i32 dimmed) {
    ui::draw_ui_icon(make_prim_ops(), &SetSprt8, sprite_x, sprite_y, icon_id, dimmed);
}

void UI_WindowDrawFrame(bof3::i16 fx, bof3::i16 fy, bof3::i16 fw, bof3::i16 fh, bof3::i32 mode_pair_flag) {
    ui::draw_window_frame(make_prim_ops(), window_style_color(), fx, fy, fw, fh, mode_pair_flag);
}

void UI_WindowDrawOutline(bof3::i32 x, bof3::i32 y, bof3::i32 width, bof3::i32 height, bof3::i32 flags) {
    ui::draw_window_outline(make_prim_ops(), window_style_color(), x, y, width, height, flags);
}

void UI_DrawItemListPanel(bof3::u8* task) {
    const auto party_cursor = static_cast<bof3::usize>(static_cast<bof3::u8>(g_InoculationState[0]));
    const auto party_char = g_CharSlot[g_SaveData[kSavePartyFieldOrderOffset + party_cursor]];
    const ui::ItemListContext ctx{
        .task = task,
        .window_style = g_SaveData[kSaveWindowStyleOffset],
        .party_char_id = party_char,
        .category_ids = g_ItemCategoryIds,
        .category_counts = g_ItemCategoryCounts,
        .category_labels = g_ItemCategoryLabelPointers,
        .capacity_fmt = g_ItemCapacityFormat,
        .fmt_buffer = g_UITextFormatBuffer,
        .line1_run = s_MenuLine1Run,
        .line1_flag_run = s_MenuLine1FlagRun,
        .line2_run = s_MenuLine2Run,
        .line2_flag_run = s_MenuLine2FlagRun,
        .draw_window = &UI_WindowDraw,
        .scroll_list = &UI_ScrollList,
        .item_passes_test = &Item_PassesTest,
        .draw_item_row = &UI_ListDrawItemRow,
        .read_cmd_len = &read_cmd_adapter,
        .draw_text = &draw_text_adapter,
        .format_cap = &format_cap_adapter,
        .count_held = &Item_CountHeld,
        .draw_glyph_str = &UI_TextDrawGlyphString,
        .draw_sprite_run = &UI_SpriteDrawRun,
        .draw_sprite = &UI_SpriteDraw,
        .draw_scrollbar =
            [](const bof3::u8* marks, bof3::u8 first, bof3::i16 x, bof3::i16 y, bof3::u8 vis, bof3::u8 total,
               bof3::u8 track) { UI_ListDrawScrollbar(const_cast<bof3::u8*>(marks), first, x, y, vis, total, track); },
    };
    ui::draw_item_list_panel(ctx);
}

} // extern "C"
