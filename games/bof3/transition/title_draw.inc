#include "session_title.h"

MATCH void Title_UpdateBannerFade(void) {
    HOOK_VIEWPORT_PANORAMA();
    TitleFrame frame = session_title_frame(HOOK_VIEWPORT_LEFT());
    int i;
    for (i = 0; i < 4; ++i) {
        if (!frame.tiles[i]) continue;
        int marker = 320 + 128 * i;
        int type = GetGraphType();
        int flags = ((marker & 0x3FF) >> 6) | (type == 1 || type == 2 ? 0x200 : 0x80);
        GFX_SET_DRAW_MODE(flags);
        GFX_AddPrim(GFX_LAYER_EFFECT_FRONT, sizeof(DR_MODE));
        int x = SCREEN_WIDTH - (int)frame.scroll + i * (TITLE_BANNER_WIDTH - 1);
        u8* prim = Title_BuildGlyphPrim((s16)x, 24, (u8)(i + 11), 2, 0);
        u8 alpha = frame.tiles[i];
        setRGB0((SPRT*)prim, alpha, alpha, alpha);
    }
}

MATCH void Title_UpdateWindowFade(void) {
    TitleFrame frame = session_title_view();
    if (!frame.prompt) return;
    u8 secondary = (u8)frame.secondary;
    u8 primary = (u8)frame.primary;
    Title_DrawChoicePanels(secondary < 128, secondary, frame.marker);
    Title_DrawIconPair(26, 24, secondary < 128, secondary);
    Title_DrawLabelPair(-6, 28, primary < 128, primary);
}
