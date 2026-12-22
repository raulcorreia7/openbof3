#include <bof3/ui_text_ops.hpp>

#include <array>
#include <cstddef>

namespace {

extern "C" {
void SYS_ThreadRegister(bof3::u32 slot, bof3::ui_text_ops::CallbackFn fn);
void SYS_ThreadWait(bof3::u32 frames);
bof3::u16 GetTPage(bof3::i32 tp, bof3::i32 abr, bof3::i32 x, bof3::i32 y);
void SetDrawMode(void* prim, bof3::i32 dfe, bof3::i32 dtd, bof3::i32 tpage, void* tw);
void SetSprt(void* prim);
void SetPolyFT4(void* prim);
void SetSemiTrans(void* prim, bof3::i32 abe);
void GFX_AddPrim(bof3::i32 layer, bof3::i32 size);

extern bof3::u8 g_SysThreads[];
extern bof3::ui_text_ops::CallbackFn g_UIModeLocals[bof3::ui_text_ops::kUIModeLocalCount];
extern bof3::ui_text_ops::UvRect g_UISpriteRects832[];
extern bof3::ui_text_ops::UvRect g_UISpriteRects896[];
extern bof3::u8* g_GfxPrimCursor;
extern bof3::u8 g_UIIconClutColumns[bof3::ui_text_ops::kIconCount];
} // extern "C"

bof3::ui_text_ops::GfxCallbacks gfx_callbacks() noexcept {
    return bof3::ui_text_ops::GfxCallbacks{
        .prim_cursor = &g_GfxPrimCursor,
        .set_sprt = &SetSprt,
        .set_poly_ft4 = &SetPolyFT4,
        .set_semi_trans = &SetSemiTrans,
        .set_draw_mode = &SetDrawMode,
        .get_tpage = &GetTPage,
        .add_prim = &GFX_AddPrim,
    };
}

} // namespace

extern "C" {

void UI_ModeDispatchLocal(void) {
    std::array<bof3::ui_text_ops::CallbackFn, bof3::ui_text_ops::kUIModeLocalCount> table{};
    for (bof3::usize i = 0u; i < table.size(); ++i) {
        table[i] = g_UIModeLocals[i];
    }
    bof3::ui_text_ops::mode_dispatch_local(table, g_SysThreads);
}

void UI_ModeSet(bof3::u16 local_mode) {
    bof3::ui_text_ops::mode_set(g_SysThreads, local_mode, &SYS_ThreadRegister, &UI_ModeDispatchLocal);
}

void UI_ModeSetWait(bof3::u16 local_mode) {
    bof3::ui_text_ops::mode_set_wait(g_SysThreads, local_mode, &SYS_ThreadRegister, &UI_ModeDispatchLocal,
                                     &SYS_ThreadWait);
}

bof3::ui_text_ops::UvRect* UI_SpriteGetRect(bof3::u8 sprite_id, bof3::u8 flags) {
    return bof3::ui_text_ops::sprite_get_rect(g_UISpriteRects832, g_UISpriteRects896, sprite_id, flags);
}

void UI_SpriteDraw(bof3::i16 x, bof3::i16 y, bof3::u8 sprite_id, bof3::u8 flags) {
    bof3::ui_text_ops::sprite_draw(x, y, sprite_id, flags, &UI_SpriteGetRect, gfx_callbacks());
}

void UI_SpriteDrawRun(bof3::i16 base_x, bof3::i16 base_y, const bof3::ui_text_ops::SpriteRunPart* run, bof3::u8 flags) {
    bof3::ui_text_ops::sprite_draw_run(base_x, base_y, run, flags, gfx_callbacks(), &UI_SpriteDraw);
}

void UI_IconDrawCell(bof3::u8 index, bof3::u16 x, bof3::u16 y, bof3::u8 width, bof3::u8 height, bof3::u8 shade) {
    std::array<bof3::u8, bof3::ui_text_ops::kIconCount> clut_columns{};
    for (bof3::usize i = 0u; i < clut_columns.size(); ++i) {
        clut_columns[i] = g_UIIconClutColumns[i];
    }
    bof3::ui_text_ops::icon_draw_cell(clut_columns, index, x, y, width, height, shade, gfx_callbacks());
}

} // extern "C"
