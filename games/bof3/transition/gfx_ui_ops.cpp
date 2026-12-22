#include <bof3/domain/ui/cursor_draw.hpp>
#include <bof3/domain/ui/gfx_primitives.hpp>
#include <bof3/domain/ui/panel_box.hpp>
#include <bof3/domain/ui/text_stream.hpp>
#include <bof3/domain/ui/vram_transfer.hpp>

#include <cstring>

namespace {

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::u32 kTextArenaBaseAddr = 0x80010000u;
constexpr bof3::usize kAreaRuntimeCodeBaseOffset = 0x18u;
constexpr bof3::usize kMsgPhaseOffset = 0x28u;
constexpr bof3::usize kGameLeaderNameOffset = 0x84u;
constexpr bof3::usize kSaveWindowStyleOffset = 0x7Au;
constexpr bof3::usize kSaveCharNamesOffset = 0x8Fu;

static_assert(bof3::gfx_ui_ops::kPrimSizePolyFt4 == 0x2Cu);
static_assert(bof3::gfx_ui_ops::kPrimSizePolyGt4 == 0x38u);
static_assert(bof3::gfx_ui_ops::kPrimSizeLineF2 == 0x14u);
static_assert(bof3::gfx_ui_ops::kPrimSizeLineF4 == 0x20u);
static_assert(bof3::gfx_ui_ops::kPrimSizeSprt == 0x18u);
static_assert(bof3::gfx_ui_ops::kPrimSizeTile == 0x14u);
static_assert(bof3::gfx_ui_ops::kPrimSizeDrMode == 0x10u);

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void GFX_AddDrawMode(bof3::i32 tpage);
void GFX_AddLayerDrawMode(bof3::u32 layer, bof3::i32 tpage);
void CatPrim(void* p0, void* p1);
void SetLineF2(void* p);
void SetLineF4(void* p);
void SetPolyF4(void* p);
void SetPolyFT4(void* p);
void SetPolyGT4(void* p);
void SetSprt(void* p);
void SetTile(void* p);
void SetDrawMode(void* p, bof3::i32 dfe, bof3::i32 dtd, bof3::i32 tpage, void* tw);
bof3::i32 ClearImage(void* rect, bof3::u8 r, bof3::u8 g, bof3::u8 b);
bof3::i32 LoadImage(void* rect, bof3::u32* data);
void UI_TextDraw(bof3::i32 x, bof3::i32 y, bof3::i32 color, bof3::i32 max_len, bof3::u8* text);

extern bof3::u8* g_GfxPrimCursor;
extern bof3::u8 g_GfxBufferIndex;
extern bof3::u8* g_GfxOTHeads[];
extern bof3::u8 g_GfxTransferCount;
extern bof3::u16 g_GfxTransferDestParams[];
extern bof3::u32 g_GfxTransferSources[];
extern bof3::u8 g_AreaRuntime[];
extern bof3::u32 g_FrameCount;
extern bof3::u8 g_UIMessageState[];
extern const bof3::u8 g_TextRowOffsets[];
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_Game[];
extern bof3::u8 g_TextVariables[];
} // extern "C"

void clear_image_adapter(const bof3::gfx_ui_ops::Rect16* rect, bof3::u8 r, bof3::u8 g, bof3::u8 b) {
    (void)ClearImage(const_cast<bof3::gfx_ui_ops::Rect16*>(rect), r, g, b);
}

void load_image_adapter(const bof3::gfx_ui_ops::Rect16* rect, bof3::u32* data) {
    (void)LoadImage(const_cast<bof3::gfx_ui_ops::Rect16*>(rect), data);
}

void set_draw_mode_adapter(void* prim, bof3::i32 dfe, bof3::i32 dtd, bof3::i32 tpage,
                           const bof3::gfx_ui_ops::Rect16* tw) {
    SetDrawMode(prim, dfe, dtd, tpage, const_cast<bof3::gfx_ui_ops::Rect16*>(tw));
}

void add_layer_draw_mode_adapter(bof3::u32 layer, bof3::i32 tpage) {
    SetDrawMode(g_GfxPrimCursor, 0, 0, tpage, nullptr);
    auto* arena_end = static_cast<bof3::u8*>(
        psx_host_ptr(bof3::gfx_ui_ops::kPrimArenaBase +
                     static_cast<bof3::u32>(g_GfxBufferIndex) * bof3::gfx_ui_ops::kPrimBufferStride));
    bof3::u8* const prim = g_GfxPrimCursor;
    if (prim + bof3::gfx_ui_ops::kPrimSizeDrMode < arena_end) {
        const bof3::u32 idx = layer & 0xFFu;
        CatPrim(g_GfxOTHeads[idx], prim);
        g_GfxOTHeads[idx] = prim;
        g_GfxPrimCursor = prim + bof3::gfx_ui_ops::kPrimSizeDrMode;
    }
}

void add_draw_mode_adapter(bof3::i32 tpage) {
    add_layer_draw_mode_adapter(bof3::gfx_ui_ops::kGfxLayerUi, tpage);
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
        .add_layer_draw_mode = &add_layer_draw_mode_adapter,
        .set_line_f2 = &SetLineF2,
        .set_line_f4 = &SetLineF4,
        .set_poly_f4 = &SetPolyF4,
        .set_poly_ft4 = &SetPolyFT4,
        .set_poly_gt4 = &SetPolyGT4,
        .set_sprt = &SetSprt,
        .set_tile = &SetTile,
        .set_draw_mode = &set_draw_mode_adapter,
        .clear_image = &clear_image_adapter,
        .load_image = &load_image_adapter,
    };
}

bof3::u8** upload_cursor_slot() noexcept {
    return reinterpret_cast<bof3::u8**>(g_AreaRuntime + kAreaRuntimeCodeBaseOffset);
}

const bof3::u8* resolve_link_adapter(bof3::u8 index) noexcept {
    const auto link_off =
        bof3::gfx_ui_ops::read_at<bof3::u32>(static_cast<const bof3::u8*>(psx_host_ptr(kTextArenaBaseAddr)), 4u);
    const auto* base = static_cast<const bof3::u8*>(psx_host_ptr(kTextArenaBaseAddr + link_off));
    const auto rel = bof3::gfx_ui_ops::read_at<bof3::u16>(base, static_cast<bof3::usize>(index) * 2u);
    return base + rel;
}

void draw_text_adapter(bof3::i32 x, bof3::i32 y, bof3::i32 color, bof3::i32 max_len, const bof3::u8* text) {
    UI_TextDraw(x, y, color, max_len, const_cast<bof3::u8*>(text));
}

} // namespace

extern "C" {

void GFX_ClearRect(bof3::i16 x, bof3::i16 y, bof3::i16 width, bof3::i16 height) {
    bof3::gfx_ui_ops::clear_rect(make_prim_ops(), x, y, width, height);
}

void GFX_AddPrim(bof3::u32 ot_index, bof3::u32 prim_size) {
    bof3::gfx_ui_ops::add_prim(make_prim_ops(), ot_index, prim_size);
}

void GFX_DrawLine(bof3::i16 x0, bof3::i16 y0, bof3::i16 x1, bof3::i16 y1, bof3::u8 r, bof3::u8 g, bof3::u8 b,
                  bof3::i32 blend) {
    bof3::gfx_ui_ops::draw_line(make_prim_ops(), x0, y0, x1, y1, r, g, b, blend);
}

void GFX_ExpandRGB555(bof3::u32* pixels, bof3::gfx_ui_ops::Rect16 rect) {
    bof3::gfx_ui_ops::expand_rgb555(make_prim_ops(), upload_cursor_slot(), pixels, rect);
}

void GFX_DecodeLzss(bof3::u32* packed, bof3::gfx_ui_ops::Rect16 rect) {
    auto* ring = static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
    bof3::gfx_ui_ops::decode_lzss(make_prim_ops(), upload_cursor_slot(), ring, packed, rect);
}

void GFX_UpdateTransferQueue(void) {
    bof3::u8* resolved[20]{};
    const auto count = g_GfxTransferCount;
    for (bof3::u8 i = 0; i < count; ++i) {
        resolved[i] = static_cast<bof3::u8*>(psx_host_ptr(g_GfxTransferSources[i]));
    }
    auto* ring = static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
    bof3::gfx_ui_ops::update_transfer_queue(make_prim_ops(), &g_GfxTransferCount, g_GfxTransferDestParams, resolved,
                                            upload_cursor_slot(), ring);
}

void UI_CursorDraw(bof3::u16 x, bof3::u16 y, bof3::i32) {
    bof3::gfx_ui_ops::cursor_draw(make_prim_ops(), x, y);
}

void UI_MessageDrawWaitMarker(bof3::i16 x, bof3::i16 y) {
    bof3::gfx_ui_ops::message_draw_wait_marker(make_prim_ops(), g_FrameCount, x, y);
}

void UI_CursorDrawName(bof3::i32 line_x, bof3::i32 line_y, bof3::i32 line_length, bof3::i32 line_mode) {
    bof3::gfx_ui_ops::cursor_draw_name(make_prim_ops(), line_x, line_y, line_length, line_mode);
}

void UI_CursorDrawBox(bof3::i16 x, bof3::i16 y, bof3::i32 width, bof3::i32 height, bof3::u8 use_frame_shade) {
    bof3::gfx_ui_ops::cursor_draw_box(make_prim_ops(), g_FrameCount, x, y, width, height, use_frame_shade);
}

void UI_TextDrawGlyph(bof3::i32 color, bof3::u8* text) {
    bof3::gfx_ui_ops::text_draw_glyph(make_prim_ops(), g_UIMessageState + kMsgPhaseOffset, g_TextRowOffsets, color,
                                      text);
}

void UI_WindowDrawLine(bof3::i16 start_x, bof3::i16 start_y, bof3::i16 end_x, bof3::i16 end_y, bof3::u8 gray) {
    bof3::gfx_ui_ops::window_draw_line(make_prim_ops(), start_x, start_y, end_x, end_y, gray);
}

void UI_WindowDrawBoxOutline(bof3::i32 x, bof3::i32 y, bof3::u8 width, bof3::u8 height) {
    bof3::gfx_ui_ops::window_draw_box_outline(make_prim_ops(), x, y, width, height);
}

void UI_WindowDrawPanelBox(bof3::i16 x, bof3::i16 y, bof3::u8 w, bof3::u8 h) {
    const auto style = bof3::gfx_ui_ops::read_at<bof3::i8>(g_SaveData, kSaveWindowStyleOffset);
    bof3::gfx_ui_ops::window_draw_panel_box(make_prim_ops(), style, x, y, w, h);
}

bof3::u8* UI_TextDrawAt(bof3::i32 x, bof3::i32 y, bof3::u8* text) {
    const bof3::gfx_ui_ops::TextDrawContext ctx{
        .text_vars = g_TextVariables,
        .leader_name = g_Game + kGameLeaderNameOffset,
        .char_names = g_SaveData + kSaveCharNamesOffset,
        .resolve_link = &resolve_link_adapter,
        .draw_text = &draw_text_adapter,
    };
    return const_cast<bof3::u8*>(bof3::gfx_ui_ops::text_draw_at(ctx, x, y, text));
}

} // extern "C"
