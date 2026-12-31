#include <engine/client/ui/ui.hpp>
#include <engine/core/json/json.hpp>

#include <algorithm>
#include <utility>

namespace client {

namespace {

[[nodiscard]] f32 ClampDim(f32 val, f32 min_v, f32 max_v) noexcept {
    if (min_v > 0.0f && val < min_v) val = min_v;
    if (max_v > 0.0f && val > max_v) val = max_v;
    return std::max(0.0f, val);
}

[[nodiscard]] Vec2 ResolveNodeSize(const UIStyle& style, f32 avail_w, f32 avail_h) noexcept {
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
    return Vec2{ClampDim(w, style.min_width, max_w), ClampDim(h, style.min_height, max_h)};
}

[[nodiscard]] std::vector<f32> ComputeChildMainSizes(const std::vector<UINode>& children, bool is_row, f32 main_avail,
                                                     f32 total_gap, f32& sum_main) {
    const usize count = children.size();
    std::vector<f32> base_main(count, 0.0f);
    f32 fixed_main = 0.0f;
    f32 total_grow = 0.0f;
    usize auto_count = 0u;
    for (usize i = 0; i < count; ++i) {
        const UIStyle& cs = children[i].style;
        const f32 basis = is_row ? cs.width : cs.height;
        base_main[i] = basis > 0.0f ? basis : 0.0f;
        fixed_main += base_main[i];
        total_grow += cs.flex_grow;
        if (base_main[i] == 0.0f && cs.flex_grow <= 0.0f) ++auto_count;
    }

    const f32 remaining = std::max(0.0f, main_avail - fixed_main - total_gap);
    std::vector<f32> child_main(count, 0.0f);
    sum_main = 0.0f;
    for (usize i = 0; i < count; ++i) {
        const UIStyle& cs = children[i].style;
        f32 sz = base_main[i];
        if (total_grow > 0.0f && cs.flex_grow > 0.0f) {
            sz += remaining * (cs.flex_grow / total_grow);
        } else if (sz == 0.0f && total_grow == 0.0f && auto_count > 0u) {
            sz = remaining / static_cast<f32>(auto_count);
        }
        const f32 min_m = is_row ? cs.min_width : cs.min_height;
        const f32 max_m = is_row ? cs.max_width : cs.max_height;
        child_main[i] = ClampDim(sz, min_m, max_m);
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

void ResolveJustify(FlexJustify justify, f32 main_avail, f32 sum_main, f32 total_gap, usize count, f32& cursor,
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
        if (count > 1) gap = std::max(0.0f, (main_avail - sum_main) / static_cast<f32>(count - 1));
        break;
    }
}

void ResolveCrossAxis(FlexAlign align, const UIStyle& child, bool is_row, f32 cross_avail, f32& child_cross,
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

void LayoutNode(UINode& node, f32 x, f32 y, f32 avail_w, f32 avail_h) {
    const Vec2 size = ResolveNodeSize(node.style, avail_w, avail_h);
    node.computed = UIRect{x, y, size.x, size.y};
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
    const auto child_main = ComputeChildMainSizes(node.children, is_row, main_avail, total_gap, sum_main);

    f32 cursor = 0.0f;
    f32 gap = node.style.gap;
    ResolveJustify(node.style.justify, main_avail, sum_main, total_gap, count, cursor, gap);

    for (usize i = 0; i < count; ++i) {
        f32 child_cross = 0.0f;
        f32 cross_offset = 0.0f;
        ResolveCrossAxis(node.style.align, node.children[i].style, is_row, cross_avail, child_cross, cross_offset);
        if (is_row) {
            LayoutNode(node.children[i], inner_x + cursor, inner_y + cross_offset, child_main[i], child_cross);
        } else {
            LayoutNode(node.children[i], inner_x + cross_offset, inner_y + cursor, child_cross, child_main[i]);
        }
        cursor += child_main[i] + gap;
    }
}

} // namespace

void ComputeFlexboxLayout(UINode& root, f32 viewport_w, f32 viewport_h) {
    LayoutNode(root, 0.0f, 0.0f, viewport_w, viewport_h);
}

// --- DebugHUDRegistry ---

void DebugHUDRegistry::RegisterPanel(StrID id, Str title, PanelFn fn) {
    RegisterPanel(DebugHUDPanelMeta{.id = id, .key = title, .title = std::move(title)}, std::move(fn));
}

void DebugHUDRegistry::RegisterPanel(DebugHUDPanelMeta meta, PanelFn fn) {
    if (meta.id.empty() && !meta.key.empty()) meta.id = StrID{meta.key};
    (void)UnregisterPanel(meta.id);
    m_panels.push_back(Panel{.meta = std::move(meta), .fn = std::move(fn)});
}

bool DebugHUDRegistry::UnregisterPanel(StrID id) {
    const usize before = m_panels.size();
    for (usize i = 0u; i < m_panels.size(); ++i) {
        if (m_panels[i].meta.id == id) {
            m_panels.erase(m_panels.begin() + static_cast<core::isize>(i));
            break;
        }
    }
    return m_panels.size() != before;
}

bool DebugHUDRegistry::SetPanelEnabled(StrID id, bool enabled) noexcept {
    for (Panel& p : m_panels) {
        if (p.meta.id == id) {
            p.meta.enabled = enabled;
            return true;
        }
    }
    return false;
}

const DebugHUDPanelMeta* DebugHUDRegistry::FindPanel(StrID id) const noexcept {
    const DebugHUDPanelMeta* match = nullptr;
    for (usize i = 0u; i < m_panels.size() && match == nullptr; ++i) {
        if (m_panels[i].meta.id == id) match = &m_panels[i].meta;
    }
    return match;
}

std::vector<DebugHUDPanelMeta> DebugHUDRegistry::Panels() const {
    std::vector<DebugHUDPanelMeta> result(m_panels.size());
    for (usize idx = 0u; idx < m_panels.size(); ++idx) result[idx] = m_panels[idx].meta;
    return result;
}

Str DebugHUDRegistry::ListPanelsJson() const {
    core::json::Writer w{m_panels.size() * core::json::kDefaultReserveBytes};
    w.BeginObject();
    w.Key("panels").BeginArray();
    for (const Panel& p : m_panels) {
        w.BeginObject();
        w.Key("key").value(StrView{p.meta.key});
        w.Key("title").value(StrView{p.meta.title});
        w.Key("category").value(StrView{p.meta.category});
        w.Key("source").value(StrView{p.meta.source});
        w.Key("enabled").value(p.meta.enabled);
        w.EndObject();
    }
    w.EndArray();
    w.EndObject();
    return w.Take();
}

void DebugHUDRegistry::RenderAll(DebugHUDContext& ctx) const {
    for (const Panel& p : m_panels) {
        if (p.meta.enabled && p.fn) p.fn(ctx);
    }
}

} // namespace client
