#include <engine/client/ui_markdown.hpp>

#include <algorithm>

namespace client {

namespace {

[[nodiscard]] bool clip_rect(UIRect local, UIRect viewport, f32 scroll_y, UIRect& clipped) noexcept {
    const f32 x0 = viewport.x + local.x;
    const f32 y0 = viewport.y + local.y - scroll_y;
    const f32 cx0 = std::max(x0, viewport.x);
    const f32 cy0 = std::max(y0, viewport.y);
    const f32 cx1 = std::min(x0 + local.w, viewport.x + viewport.w);
    const f32 cy1 = std::min(y0 + local.h, viewport.y + viewport.h);
    if (cx1 <= cx0 || cy1 <= cy0) return false;
    clipped = UIRect{cx0, cy0, cx1 - cx0, cy1 - cy0};
    return true;
}

} // namespace

void render_markdown_to_frame(sim::RenderFrameOutput& frame, const MarkdownLayout& layout, UIRect viewport,
                              u32 physical_width, u32 physical_height, u32 base_layer, f32 scroll_y) {
    if (physical_width == 0u || physical_height == 0u || viewport.w <= 0.0f || viewport.h <= 0.0f) return;
    const f32 inv_w = 1.0f / static_cast<f32>(physical_width);
    const f32 inv_h = 1.0f / static_cast<f32>(physical_height);

    for (const MarkdownLayoutQuad& q : layout.quads) {
        UIRect clipped{};
        if (!clip_rect(q.rect, viewport, scroll_y, clipped)) continue;
        frame.quads.push_back(sim::RenderQuad2D{
            .x = clipped.x * inv_w,
            .y = clipped.y * inv_h,
            .w = clipped.w * inv_w,
            .h = clipped.h * inv_h,
            .rgba = q.rgba,
            .depth = 0.0f,
            .layer = base_layer,
        });
    }

    for (const MarkdownLayoutLabel& lbl : layout.labels) {
        const f32 py = viewport.y + lbl.y - scroll_y;
        if (py + lbl.font_size < viewport.y || py > viewport.y + viewport.h) continue;
        const f32 px = viewport.x + lbl.x;
        if (px > viewport.x + viewport.w) continue;
        frame.labels.push_back(sim::RenderLabel{
            .x = px * inv_w,
            .y = py * inv_h,
            .height = lbl.font_size * inv_h,
            .text = lbl.text,
            .rgba = lbl.rgba,
            .layer = base_layer + 1u,
        });
    }
}

usize render_markdown_to_draw_list(ArenaUIDrawList& draw_list, const MarkdownLayout& layout, UIRect viewport,
                                   u32 base_layer, f32 scroll_y) noexcept {
    if (viewport.w <= 0.0f || viewport.h <= 0.0f) return 0u;
    usize emitted = 0u;
    for (const MarkdownLayoutQuad& q : layout.quads) {
        UIRect clipped{};
        if (!clip_rect(q.rect, viewport, scroll_y, clipped)) continue;
        if (!draw_list.push_quad(UIDrawQuad{.rect = clipped, .rgba = q.rgba, .layer = base_layer})) break;
        ++emitted;
    }
    return emitted;
}

} // namespace client
