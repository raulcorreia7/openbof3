#include <bof3/domain/bmagic/effect_quad.hpp>
#include <bof3/domain/menu/start_overlay_ops.hpp>

#include <cstring>

namespace {

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kScratchpadSelfOffset = 0x48u;
constexpr bof3::usize kSaveWindowClutOffset = 0x7Bu;
constexpr bof3::usize kMenuPhaseSubStepOffset = 0x01u;

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void SetDrawMode(void* prim, bof3::i32 dfe, bof3::i32 dtd, bof3::i32 tpage, void* tw);
void SetPolyFT4(void* prim);
void SetSemiTrans(void* prim, bof3::i32 abe);
void Area_CellAddPrim(bof3::i32 x, bof3::i32 y, bof3::i32 offset, bof3::i32 size);
void GFX_AddPrim(bof3::u32 layer, bof3::i32 size);
bof3::u16 GetTPage(bof3::i32 tp, bof3::i32 abr, bof3::i32 x, bof3::i32 y);
bof3::u16 GetClut(bof3::i32 x, bof3::i32 y);
bof3::i32 rcos(bof3::i32 angle);
bof3::i32 rsin(bof3::i32 angle);
void Menu_DrawClutStrip__emi_etc_start_08(bof3::i32 clut);
void Menu_SkillsOpenPanels(void);
void SND_SEPlay(bof3::u32 se_id);
bof3::u8 Party_CountOrder(bof3::i32 mode);

extern bof3::u8* g_GfxPrimCursor;
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_ConfigSelect;
extern bof3::u8 g_MenuStep[];
extern bof3::u8 g_StartSkillsCommandCursor;
extern bof3::u8 g_MenuSkillsPartyCursor;
extern bof3::u8 g_InoculationState[];
extern bof3::u8 g_UIPanelTasks[];
} // extern "C"

bof3::u8* get_self() noexcept {
    bof3::u8* self = nullptr;
    const auto* sp = static_cast<const bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
    std::memcpy(static_cast<void*>(&self), static_cast<const void*>(sp + kScratchpadSelfOffset), sizeof(self));
    return self;
}

void draw_effect_quad_common() {
    const bof3::menu_bmagic_overlay_ops::EffectQuadOps ops{
        .cursor = &g_GfxPrimCursor,
        .set_draw_mode = &SetDrawMode,
        .set_poly_ft4 = &SetPolyFT4,
        .set_semi_trans = &SetSemiTrans,
        .cell_add_prim = &Area_CellAddPrim,
        .get_tpage = &GetTPage,
        .get_clut = &GetClut,
        .rcos_fn = &rcos,
        .rsin_fn = &rsin,
    };
    bof3::menu_bmagic_overlay_ops::draw_textured_quad(ops, get_self(),
                                                      static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr)));
}

} // namespace

extern "C" {

void Effect_DrawTexturedQuad__emi_bmagic_magic145_03(void) {
    draw_effect_quad_common();
}

void Effect_DrawTexturedQuad__emi_bmagic_magic146_03(void) {
    draw_effect_quad_common();
}

void Menu_StartCursorReset(void) {
    bof3::menu_bmagic_overlay_ops::menu_start_cursor_reset(
        g_SaveData[kSaveWindowClutOffset], &g_ConfigSelect, g_MenuStep + kMenuPhaseSubStepOffset,
        &g_StartSkillsCommandCursor, g_InoculationState, &g_MenuSkillsPartyCursor,
        &Menu_DrawClutStrip__emi_etc_start_08, &Menu_SkillsOpenPanels, &SND_SEPlay);
}

void Menu_StartCardsHighlight(void) {
    const auto party_cursor = static_cast<bof3::i8>(g_InoculationState[0]);
    bof3::menu_bmagic_overlay_ops::menu_start_cards_highlight(g_UIPanelTasks, party_cursor, g_InoculationState + 1,
                                                              &Party_CountOrder);
}

bof3::u8* Menu_DrawGlyphAt(bof3::i16 x, bof3::i16 y, bof3::u8 color, bof3::u8* cursor, bof3::u8 glyph_left,
                           bof3::u8 glyph_right) {
    const bof3::menu_bmagic_overlay_ops::GlyphOps ops{
        .cursor = &g_GfxPrimCursor,
        .set_draw_mode = &SetDrawMode,
        .set_poly_ft4 = &SetPolyFT4,
        .gfx_add_prim = &GFX_AddPrim,
        .get_tpage = &GetTPage,
        .get_clut = &GetClut,
    };
    return bof3::menu_bmagic_overlay_ops::draw_glyph_at(ops, x, y, color, cursor, glyph_left, glyph_right);
}

} // extern "C"
