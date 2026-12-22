#include <bof3/ui_panel_msg_ops.hpp>

#include <cstdio>
#include <cstring>

namespace {

constexpr bof3::u32 kTextArenaBaseAddr = 0x80010000u;
constexpr bof3::u32 kAreaPaletteArenaAddr = 0x80033800u;
constexpr bof3::usize kAreaPaletteWindowBaseOffset = 0x208u;
constexpr bof3::usize kSaveMessageSpeedOffset = 0x78u;
constexpr bof3::usize kSaveWindowStyleOffset = 0x7Au;
constexpr bof3::usize kSaveCharNamesOffset = 0x8Fu;
constexpr bof3::usize kSavePartyFieldOrderOffset = 0x682u;
constexpr bof3::usize kGameLeaderCharIdOffset = 0x89u;

static_assert(bof3::ui_panel_msg_ops::kMsgTextXOffset == 0x2Cu);
static_assert(bof3::ui_panel_msg_ops::kPanelItemTableOffset == 0x20u);

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void GFX_AddDrawMode(bof3::i32 tpage);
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
void TEXT_Format(bof3::u8* dst, const char* fmt, ...);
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
void func_801D7AD0__emi_etc_game_00(bof3::u8* panel);
void func_801D5634__emi_etc_game_00(bof3::i32 mode, bof3::i16 x, bof3::i16 y, bof3::u8* table, bof3::u8 flags,
                                    bof3::u8* panel);
void func_801D50E8__emi_etc_game_00(bof3::i16 x, bof3::i16 y, bof3::i16 w, bof3::i16 h, bof3::i32 style);

extern bof3::u8* g_GfxPrimCursor;
extern bof3::u8 g_GfxBufferIndex;
extern bof3::u8* g_GfxOTHeads[];
extern bof3::u8 g_UIMessageState[];
extern bof3::u8* g_UIPanelCurrent;
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_Game[];
extern bof3::u8 g_TextVariables[];
extern const bof3::u8 g_CharSlot[];
extern const bof3::ui_panel_msg_ops::ChoiceMotionEntry g_UIMessageChoiceMotions[];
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
extern const bof3::ui_panel_msg_ops::VoidFn g_MenuOptionStepHandlers[];
extern const bof3::ui_panel_msg_ops::VoidFn g_MenuActionStepHandlers[];
extern const bof3::ui_panel_msg_ops::VoidFn g_UIPanelTaskStepHandlers[];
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

bof3::gfx_ui_ops::PrimOps make_prim_ops() noexcept {
    auto* arena_end = static_cast<bof3::u8*>(
        psx_host_ptr(bof3::gfx_ui_ops::kPrimArenaBase +
                     static_cast<bof3::u32>(g_GfxBufferIndex) * bof3::gfx_ui_ops::kPrimBufferStride));
    return bof3::gfx_ui_ops::PrimOps{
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
        .set_draw_mode =
            [](void* prim, bof3::i32 dfe, bof3::i32 dtd, bof3::i32 tpage, const bof3::gfx_ui_ops::Rect16* tw) {
                SetDrawMode(prim, dfe, dtd, tpage, const_cast<bof3::gfx_ui_ops::Rect16*>(tw));
            },
        .clear_image = nullptr,
        .load_image = nullptr,
    };
}

const bof3::u8* resolve_link_base(bof3::u8 index) noexcept {
    const auto link_off =
        bof3::ui_panel_msg_ops::read_at<bof3::u32>(static_cast<const bof3::u8*>(psx_host_ptr(kTextArenaBaseAddr)), 4u);
    const auto* base = static_cast<const bof3::u8*>(psx_host_ptr(kTextArenaBaseAddr + link_off));
    const auto rel = bof3::ui_panel_msg_ops::read_at<bof3::u16>(base, static_cast<bof3::usize>(index) * 2u);
    return base + rel;
}

const bof3::u8* resolve_link_root(bof3::u8) noexcept {
    const auto link_off =
        bof3::ui_panel_msg_ops::read_at<bof3::u32>(static_cast<const bof3::u8*>(psx_host_ptr(kTextArenaBaseAddr)), 4u);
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
    const auto* arena = static_cast<const bof3::u8*>(psx_host_ptr(kAreaPaletteArenaAddr));
    const auto style = static_cast<bof3::usize>(g_SaveData[kSaveWindowStyleOffset]);
    return bof3::ui_panel_msg_ops::read_at<bof3::u16>(arena, kAreaPaletteWindowBaseOffset + ((style << 6) | 0x20u));
}

} // namespace

extern "C" {

void UI_MessageChoiceRampBegin(void) {
    bof3::ui_panel_msg_ops::choice_ramp_begin(g_UIMessageState);
}

void UI_MessageChoiceRampStep(void) {
    auto channel =
        bof3::ui_panel_msg_ops::read_at<bof3::u16>(g_UIMessageState, bof3::ui_panel_msg_ops::kMsgFlagsOffset);
    bof3::ui_panel_msg_ops::choice_ramp_step(g_UIMessageState, &channel);
    bof3::ui_panel_msg_ops::write_at<bof3::u16>(g_UIMessageState, bof3::ui_panel_msg_ops::kMsgFlagsOffset, channel);
}

void UI_MessageChoiceRampUpdate(void) {
    auto channel =
        bof3::ui_panel_msg_ops::read_at<bof3::u16>(g_UIMessageState, bof3::ui_panel_msg_ops::kMsgFlagsOffset);
    bof3::ui_panel_msg_ops::choice_ramp_update(g_UIMessageState, &channel);
    bof3::ui_panel_msg_ops::write_at<bof3::u16>(g_UIMessageState, bof3::ui_panel_msg_ops::kMsgFlagsOffset, channel);
}

void UI_MessageChoiceBob(void) {
    auto bob =
        bof3::ui_panel_msg_ops::read_at<bof3::i8>(g_UIMessageState, bof3::ui_panel_msg_ops::kMsgPhaseOffset + 2u);
    auto blink = g_UIMessageState[bof3::ui_panel_msg_ops::kMsgPhaseOffset + 3u];
    bof3::ui_panel_msg_ops::choice_bob(g_UIMessageState, &bob, &blink);
    bof3::ui_panel_msg_ops::write_at<bof3::i8>(g_UIMessageState, bof3::ui_panel_msg_ops::kMsgPhaseOffset + 2u, bob);
    g_UIMessageState[bof3::ui_panel_msg_ops::kMsgPhaseOffset + 3u] = blink;
}

void UI_MessageChoiceShiftBegin(void) {
    bof3::ui_panel_msg_ops::choice_shift_begin(g_UIMessageState);
}

void UI_MessageChoiceShiftStep(void) {
    auto blink = g_UIMessageState[bof3::ui_panel_msg_ops::kMsgPhaseOffset + 3u];
    bof3::ui_panel_msg_ops::choice_shift_step(g_UIMessageState, &blink);
    g_UIMessageState[bof3::ui_panel_msg_ops::kMsgPhaseOffset + 3u] = blink;
}

void UI_MessageChoiceShiftUpdate(void) {
    auto blink = g_UIMessageState[bof3::ui_panel_msg_ops::kMsgPhaseOffset + 3u];
    bof3::ui_panel_msg_ops::choice_shift_update(g_UIMessageState, &blink);
    g_UIMessageState[bof3::ui_panel_msg_ops::kMsgPhaseOffset + 3u] = blink;
}

void UI_MessageDrawScript(void) {
    const bof3::ui_panel_msg_ops::MessageScriptContext ctx{
        .msg = g_UIMessageState,
        .text_vars = g_TextVariables,
        .char_names = g_SaveData + kSaveCharNamesOffset,
        .leader_char_id = g_Game[kGameLeaderCharIdOffset],
        .char_slot = g_CharSlot,
        .resolve_link = &resolve_link_base,
        .anim_state = g_UIMessageState + bof3::ui_panel_msg_ops::kMsgFlagsOffset,
        .draw_glyph = &draw_glyph_adapter,
        .draw_text = &draw_text_adapter,
    };
    bof3::ui_panel_msg_ops::message_draw_script(ctx);
}

void UI_MessageRunScript(void) {
    const bof3::ui_panel_msg_ops::MessageScriptContext ctx{
        .msg = g_UIMessageState,
        .text_vars = g_TextVariables,
        .char_names = g_SaveData + kSaveCharNamesOffset,
        .leader_char_id = g_Game[kGameLeaderCharIdOffset],
        .char_slot = g_CharSlot,
        .resolve_link = &resolve_link_root,
        .choice_motions = g_UIMessageChoiceMotions,
        .speed_delays = g_UIMessageSpeedDelays,
        .message_speed = g_SaveData[kSaveMessageSpeedOffset],
        .pad_held = bof3::ui_panel_msg_ops::read_at<bof3::u16>(g_PadStates, 0u),
        .speed_up_mask = g_InputMasks[0],
        .play_se = &SND_SEPlay,
    };
    bof3::ui_panel_msg_ops::message_run_script(ctx);
}

void UI_ListDrawItemRow(bof3::i16 record_x, bof3::i32 record_y, bof3::u8 text_shade, bof3::u8 category,
                        bof3::i32 item_id, bof3::i32 quantity, bof3::i32 sprite_flag) {
    const auto icon = Item_GetIcon(category, static_cast<bof3::u8>(item_id));
    const auto row = record_y + 2;
    bof3::ui_panel_msg_ops::ui_icon_draw(make_prim_ops(), &SetSprt8, record_x, row & 0xFFFF, s_ItemSpriteIds[icon],
                                         sprite_flag);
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
    bof3::ui_panel_msg_ops::ui_icon_draw(make_prim_ops(), &SetSprt8, x & 0xFFFF, y2 & 0xFFFF, s_ItemIconIds[element],
                                         flags);
    UI_TextDraw(x + 10, y, shade, Game_ReadCommand(name) & 0xFF, name);
    (void)std::sprintf(reinterpret_cast<char*>(g_UITextFormatBuffer), g_UIListAbilityRowFormat, cost);
    UI_TextDrawGlyphString(x + 109, y2, shade, g_UITextFormatBuffer);
}

void UI_ListDrawScrollbar(bof3::u8* marks, bof3::u8 thumb_top, bof3::i16 x, bof3::i16 y, bof3::u8 thumb_size,
                          bof3::u8 total, bof3::u8 track_size) {
    bof3::ui_panel_msg_ops::list_draw_scrollbar(make_prim_ops(), marks, thumb_top, x, y, thumb_size, total, track_size);
}

void UI_PanelUpdateOption(void) {
    g_MenuOptionStepHandlers[g_UIPanelCurrent[bof3::ui_panel_msg_ops::kPanelStateOffset]]();
    func_801D7AD0__emi_etc_game_00(g_UIPanelCurrent);
}

void UI_PanelSlideOutOption(void) {
    bof3::ui_panel_msg_ops::panel_advance(g_UIPanelCurrent, bof3::ui_panel_msg_ops::kPanelPosXOffset,
                                          bof3::ui_panel_msg_ops::kPanelStepX, bof3::ui_panel_msg_ops::kScreenWidth);
}

void UI_PanelSlideLeft(void) {
    bof3::ui_panel_msg_ops::panel_slide_left(g_UIPanelCurrent);
}

void UI_PanelUpdateAction(void) {
    g_MenuActionStepHandlers[g_UIPanelCurrent[bof3::ui_panel_msg_ops::kPanelStateOffset]]();
    const auto px =
        bof3::ui_panel_msg_ops::read_at<bof3::i16>(g_UIPanelCurrent, bof3::ui_panel_msg_ops::kPanelPosXOffset);
    const auto py =
        bof3::ui_panel_msg_ops::read_at<bof3::i16>(g_UIPanelCurrent, bof3::ui_panel_msg_ops::kPanelPosYOffset);
    auto* table =
        bof3::ui_panel_msg_ops::read_at<bof3::u8*>(g_UIPanelCurrent, bof3::ui_panel_msg_ops::kPanelItemTableOffset);
    func_801D5634__emi_etc_game_00(7, px, py, table, g_UIPanelCurrent[bof3::ui_panel_msg_ops::kPanelFlagsOffset],
                                   g_UIPanelCurrent);
}

void UI_PanelSlideOutAction(void) {
    bof3::ui_panel_msg_ops::panel_retreat(g_UIPanelCurrent, bof3::ui_panel_msg_ops::kPanelPosXOffset,
                                          bof3::ui_panel_msg_ops::kPanelStepX, bof3::ui_panel_msg_ops::kPanelFloorX);
}

void UI_PanelSetPosX(void) {
    bof3::ui_panel_msg_ops::panel_advance(g_UIPanelCurrent, bof3::ui_panel_msg_ops::kPanelPosXOffset,
                                          bof3::ui_panel_msg_ops::kPanelStepX, 17);
}

void UI_PanelUpdateTask(void) {
    g_UIPanelTaskStepHandlers[g_UIPanelCurrent[bof3::ui_panel_msg_ops::kPanelStateOffset]]();
    const auto px =
        bof3::ui_panel_msg_ops::read_at<bof3::i16>(g_UIPanelCurrent, bof3::ui_panel_msg_ops::kPanelPosXOffset);
    const auto py =
        bof3::ui_panel_msg_ops::read_at<bof3::i16>(g_UIPanelCurrent, bof3::ui_panel_msg_ops::kPanelPosYOffset);
    const auto w =
        bof3::ui_panel_msg_ops::read_at<bof3::i16>(g_UIPanelCurrent, bof3::ui_panel_msg_ops::kPanelMsgWOffset);
    func_801D50E8__emi_etc_game_00(px, py, w, 0x13,
                                   static_cast<bof3::i32>(static_cast<bof3::i8>(g_SaveData[kSaveWindowStyleOffset])));
    const auto msg_id =
        bof3::ui_panel_msg_ops::read_at<bof3::i16>(g_UIPanelCurrent, bof3::ui_panel_msg_ops::kPanelMsgIdOffset);
    if (msg_id != 0) {
        UI_TextDraw(px + 7, py + 3, 0, 0xFF, UI_MessageGetText(static_cast<bof3::u16>(msg_id)));
    }
}

void UI_PanelSlideOutTask(void) {
    bof3::ui_panel_msg_ops::panel_retreat(g_UIPanelCurrent, bof3::ui_panel_msg_ops::kPanelPosYOffset,
                                          bof3::ui_panel_msg_ops::kPanelStepY, bof3::ui_panel_msg_ops::kPanelHiddenY);
}

void UI_PanelSlideInTaskTop(void) {
    bof3::ui_panel_msg_ops::panel_advance(g_UIPanelCurrent, bof3::ui_panel_msg_ops::kPanelPosYOffset,
                                          bof3::ui_panel_msg_ops::kPanelStepY, 16);
}

void UI_PanelSlideInTaskLow(void) {
    bof3::ui_panel_msg_ops::panel_advance(g_UIPanelCurrent, bof3::ui_panel_msg_ops::kPanelPosYOffset,
                                          bof3::ui_panel_msg_ops::kPanelStepY, 40);
}

void UI_WindowDraw(bof3::u16 x, bof3::u16 y, bof3::u16 width, bof3::u16 height, bof3::i32 frame_flags,
                   bof3::u8 palette) {
    bof3::ui_panel_msg_ops::ui_window_draw(make_prim_ops(), x, y, width, height, frame_flags, palette);
}

void UI_GlyphDraw(bof3::i32 sprite_x, bof3::i32 sprite_y, bof3::i32 texture_index, bof3::i32 dimmed) {
    bof3::ui_panel_msg_ops::ui_glyph_draw(make_prim_ops(), &SetSprt8, sprite_x, sprite_y, texture_index, dimmed);
}

void UI_IconDraw(bof3::i32 sprite_x, bof3::i32 sprite_y, bof3::i32 icon_id, bof3::i32 dimmed) {
    bof3::ui_panel_msg_ops::ui_icon_draw(make_prim_ops(), &SetSprt8, sprite_x, sprite_y, icon_id, dimmed);
}

void UI_WindowDrawFrame(bof3::i16 fx, bof3::i16 fy, bof3::i16 fw, bof3::i16 fh, bof3::i32 mode_pair_flag) {
    bof3::ui_panel_msg_ops::ui_window_draw_frame(make_prim_ops(), window_style_color(), fx, fy, fw, fh, mode_pair_flag);
}

void UI_WindowDrawOutline(bof3::i32 x, bof3::i32 y, bof3::i32 width, bof3::i32 height, bof3::i32 flags) {
    bof3::ui_panel_msg_ops::ui_window_draw_outline(make_prim_ops(), window_style_color(), x, y, width, height, flags);
}

void UI_DrawItemListPanel(bof3::u8* task) {
    const auto party_cursor = static_cast<bof3::usize>(static_cast<bof3::i8>(g_InoculationState[0]));
    const auto party_char = g_CharSlot[g_SaveData[kSavePartyFieldOrderOffset + party_cursor]];
    const bof3::ui_panel_msg_ops::ItemListContext ctx{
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
    bof3::ui_panel_msg_ops::draw_item_list_panel(ctx);
}

} // extern "C"
