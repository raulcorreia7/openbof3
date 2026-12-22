#include <engine/client/ui.hpp>

#include <algorithm>
#include <utility>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL_gamepad.h>
  #include <SDL3/SDL_init.h>
#endif

namespace engine::client {

namespace {

[[nodiscard]] f32 clamp_dim(f32 val, f32 min_v, f32 max_v) noexcept {
    if (min_v > 0.0f && val < min_v) val = min_v;
    if (max_v > 0.0f && val > max_v) val = max_v;
    return std::max(0.0f, val);
}

[[nodiscard]] Vec2 resolve_node_size(const UiStyle& style, f32 avail_w, f32 avail_h) noexcept {
    f32 w = style.width > 0.0f ? std::min(style.width, avail_w) : avail_w;
    f32 h = style.height > 0.0f ? std::min(style.height, avail_h) : avail_h;

    if (style.aspect_ratio > 0.0f) {
        if (style.width > 0.0f && style.height <= 0.0f) {
            h = w / style.aspect_ratio;
        } else if (style.height > 0.0f && style.width <= 0.0f) {
            w = h * style.aspect_ratio;
        }
    }

    const f32 max_w = style.max_width > 0.0f ? std::min(style.max_width, avail_w) : avail_w;
    const f32 max_h = style.max_height > 0.0f ? std::min(style.max_height, avail_h) : avail_h;
    return Vec2{clamp_dim(w, style.min_width, max_w), clamp_dim(h, style.min_height, max_h)};
}

[[nodiscard]] std::vector<f32> compute_child_main_sizes(const std::vector<UiNode>& children, bool is_row,
                                                        f32 main_avail, f32 total_gap, f32& sum_main) {
    const usize count = children.size();
    std::vector<f32> base_main(count, 0.0f);
    f32 fixed_main = 0.0f;
    f32 total_grow = 0.0f;
    for (usize i = 0; i < count; ++i) {
        const UiStyle& cs = children[i].style;
        const f32 basis = is_row ? cs.width : cs.height;
        base_main[i] = basis > 0.0f ? basis : 0.0f;
        fixed_main += base_main[i];
        total_grow += cs.flex_grow;
    }

    const f32 remaining = std::max(0.0f, main_avail - fixed_main - total_gap);
    std::vector<f32> child_main(count, 0.0f);
    sum_main = 0.0f;
    for (usize i = 0; i < count; ++i) {
        const UiStyle& cs = children[i].style;
        f32 sz = base_main[i];
        if (total_grow > 0.0f && cs.flex_grow > 0.0f) {
            sz += remaining * (cs.flex_grow / total_grow);
        } else if (sz == 0.0f && total_grow == 0.0f) {
            sz = (main_avail - total_gap) / static_cast<f32>(count);
        }
        const f32 min_m = is_row ? cs.min_width : cs.min_height;
        const f32 max_m = is_row ? cs.max_width : cs.max_height;
        child_main[i] = clamp_dim(sz, min_m, max_m);
        sum_main += child_main[i];
    }

    // Shrink proportionally if children overflow main axis.
    const f32 max_content_main = std::max(0.0f, main_avail - total_gap);
    if (sum_main > max_content_main && sum_main > 0.0f) {
        const f32 scale = max_content_main / sum_main;
        sum_main = 0.0f;
        for (f32& sz : child_main) {
            sz *= scale;
            sum_main += sz;
        }
    }
    return child_main;
}

void resolve_justify(FlexJustify justify, f32 main_avail, f32 sum_main, f32 total_gap, usize count, f32& cursor,
                     f32& gap) noexcept {
    const f32 free_main = std::max(0.0f, main_avail - sum_main - total_gap);
    switch (justify) {
    case FlexJustify::Start:
        cursor = 0.0f;
        break;
    case FlexJustify::Center:
        cursor = free_main * 0.5f;
        break;
    case FlexJustify::End:
        cursor = free_main;
        break;
    case FlexJustify::SpaceBetween:
        cursor = 0.0f;
        if (count > 1) gap = (main_avail - sum_main) / static_cast<f32>(count - 1);
        break;
    }
}

void resolve_cross_axis(FlexAlign align, const UiStyle& child, bool is_row, f32 cross_avail, f32& child_cross,
                        f32& cross_offset) noexcept {
    const f32 pref_cross = is_row ? child.height : child.width;
    child_cross = (align == FlexAlign::Stretch && pref_cross <= 0.0f)
                      ? cross_avail
                      : std::min(pref_cross > 0.0f ? pref_cross : cross_avail, cross_avail);
    cross_offset = 0.0f;
    if (align == FlexAlign::Center) {
        cross_offset = (cross_avail - child_cross) * 0.5f;
    } else if (align == FlexAlign::End) {
        cross_offset = cross_avail - child_cross;
    }
}

void layout_node(UiNode& node, f32 x, f32 y, f32 avail_w, f32 avail_h) {
    const Vec2 size = resolve_node_size(node.style, avail_w, avail_h);
    node.computed = UiRect{x, y, size.x, size.y};
    if (node.children.empty()) return;

    const f32 pad = node.style.padding;
    const f32 inner_x = x + pad;
    const f32 inner_y = y + pad;
    const f32 inner_w = std::max(0.0f, size.x - 2.0f * pad);
    const f32 inner_h = std::max(0.0f, size.y - 2.0f * pad);
    const bool is_row = node.style.direction == FlexDirection::Row;
    const f32 main_avail = is_row ? inner_w : inner_h;
    const f32 cross_avail = is_row ? inner_h : inner_w;
    const usize count = node.children.size();
    const f32 total_gap = count > 1 ? node.style.gap * static_cast<f32>(count - 1) : 0.0f;

    f32 sum_main = 0.0f;
    const auto child_main = compute_child_main_sizes(node.children, is_row, main_avail, total_gap, sum_main);

    f32 cursor = 0.0f;
    f32 gap = node.style.gap;
    resolve_justify(node.style.justify, main_avail, sum_main, total_gap, count, cursor, gap);

    for (usize i = 0; i < count; ++i) {
        f32 child_cross = 0.0f;
        f32 cross_offset = 0.0f;
        resolve_cross_axis(node.style.align, node.children[i].style, is_row, cross_avail, child_cross, cross_offset);
        if (is_row) {
            layout_node(node.children[i], inner_x + cursor, inner_y + cross_offset, child_main[i], child_cross);
        } else {
            layout_node(node.children[i], inner_x + cross_offset, inner_y + cursor, child_cross, child_main[i]);
        }
        cursor += child_main[i] + gap;
    }
}

} // namespace

void compute_flexbox_layout(UiNode& root, f32 viewport_w, f32 viewport_h) {
    layout_node(root, 0.0f, 0.0f, viewport_w, viewport_h);
}

// --- DebugHudRegistry ---

void DebugHudRegistry::register_panel(StrId id, Str title, PanelFn fn) {
    (void)unregister_panel(id);
    panels_.push_back(Panel{id, std::move(title), std::move(fn)});
}

bool DebugHudRegistry::unregister_panel(StrId id) {
    const auto it = std::ranges::find_if(panels_, [id](const Panel& p) { return p.id == id; });
    if (it == panels_.end()) return false;
    panels_.erase(it);
    return true;
}

void DebugHudRegistry::render_all(DebugHudContext& ctx) const {
    for (const Panel& p : panels_) {
        if (p.fn) p.fn(ctx);
    }
}

// --- SDL3 Gamepad seam ---

std::vector<GamepadState> poll_gamepads() {
    std::vector<GamepadState> out;
#if defined(ENGINE_HAS_SDL3)
    if (!SDL_WasInit(SDL_INIT_GAMEPAD)) {
        return out;
    }
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (ids != nullptr) {
        out.reserve(static_cast<usize>(count));
        for (int i = 0; i < count; ++i) {
            GamepadState st{};
            st.connected = true;
            out.push_back(st);
        }
        SDL_free(ids);
    }
#endif
    return out;
}

} // namespace engine::client
