#include <engine/client/ui/mod_gui_renderer.hpp>
#include <engine/core/hash.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cmath>
#include <ranges>
#include <utility>

namespace client::ui {
namespace internal {

inline constexpr core::f32 kRootPadding = 8.0f;
inline constexpr core::f32 kRootGap = 6.0f;
inline constexpr core::f32 kContainerPadding = 6.0f;
inline constexpr core::f32 kContainerGap = 4.0f;
inline constexpr core::f32 kDefaultLeafHeight = 28.0f;
inline constexpr core::f32 kLabelPaddingX = 6.0f;
inline constexpr core::f32 kSliderThumbWidth = 8.0f;
inline constexpr core::f32 kScrollBarWidth = 6.0f;
inline constexpr core::u32 kLayerStepPerDepth = 2u;
inline constexpr core::u32 kMaxLayoutDepth = 64u;
inline constexpr core::StrView kOverlayPrefix = "mod_gui:";
inline constexpr core::StrView kBuiltinOverlaySuffix = "builtin";

inline constexpr Vec4 kPanelBgColor{0.10f, 0.12f, 0.16f, 0.88f};
inline constexpr Vec4 kTableBgColor{0.08f, 0.10f, 0.14f, 0.92f};
inline constexpr Vec4 kScrollTrackColor{0.18f, 0.21f, 0.27f, 0.75f};
inline constexpr Vec4 kButtonBgColor{0.20f, 0.30f, 0.45f, 0.95f};
inline constexpr Vec4 kButtonFocusColor{0.32f, 0.48f, 0.70f, 1.0f};
inline constexpr Vec4 kFocusRingColor{1.0f, 0.88f, 0.40f, 1.0f};
inline constexpr Vec4 kButtonDisabledColor{0.16f, 0.18f, 0.21f, 0.65f};
inline constexpr Vec4 kTrackBgColor{0.15f, 0.17f, 0.22f, 0.95f};
inline constexpr Vec4 kSliderFillColor{0.30f, 0.60f, 0.90f, 1.0f};
inline constexpr Vec4 kProgressFillColor{0.28f, 0.72f, 0.45f, 1.0f};
inline constexpr Vec4 kThumbColor{0.92f, 0.94f, 0.98f, 1.0f};
inline constexpr Vec4 kTextColor{0.94f, 0.95f, 0.98f, 1.0f};
inline constexpr Vec4 kTextDisabledColor{0.58f, 0.60f, 0.64f, 0.85f};

struct WidgetLookupKey {
    core::StrView owner_pack{};
    core::StrView id{};

    [[nodiscard]] bool operator==(const WidgetLookupKey&) const noexcept = default;
};

struct WidgetLookupKeyHash {
    [[nodiscard]] core::usize operator()(const WidgetLookupKey& key) const noexcept {
        core::u64 h = core::HashStr64(key.owner_pack);
        h = core::Fnv1a64MixU64(h, core::HashStr64(key.id));
        return static_cast<core::usize>(h);
    }
};

[[nodiscard]] constexpr bool IsContainerKind(ModWidgetKind kind) noexcept {
    return kind == ModWidgetKind::Frame || kind == ModWidgetKind::Flow || kind == ModWidgetKind::Table ||
           kind == ModWidgetKind::ScrollPane;
}

[[nodiscard]] constexpr bool IsInteractiveKind(ModWidgetKind kind) noexcept {
    return kind == ModWidgetKind::Button || kind == ModWidgetKind::Slider;
}

[[nodiscard]] constexpr bool PointInRect(const UIRect& rect, core::f32 x, core::f32 y) noexcept {
    return x >= rect.x && y >= rect.y && x <= rect.x + rect.w && y <= rect.y + rect.h;
}

[[nodiscard]] core::f64 ClampFiniteValue(core::f64 value, core::f64 min_val, core::f64 max_val) noexcept {
    if (!std::isfinite(min_val)) min_val = 0.0;
    if (!std::isfinite(max_val) || max_val < min_val) max_val = min_val;
    if (!std::isfinite(value)) return min_val;
    return std::clamp(value, min_val, max_val);
}

[[nodiscard]] core::f32 NormalizedRatio(core::f64 value, core::f64 min_val, core::f64 max_val) noexcept {
    if (!std::isfinite(min_val) || !std::isfinite(max_val) || max_val <= min_val) return 0.0f;
    const core::f64 clamped = ClampFiniteValue(value, min_val, max_val);
    return std::clamp(static_cast<core::f32>((clamped - min_val) / (max_val - min_val)), 0.0f, 1.0f);
}

[[nodiscard]] core::Str MakeOverlayId(core::StrView owner_pack) {
    core::Str id{kOverlayPrefix};
    id.append(owner_pack.empty() ? kBuiltinOverlaySuffix : owner_pack);
    return id;
}

[[nodiscard]] UIStyle StyleForWidget(const ModWidgetNode& node) noexcept {
    UIStyle style{};
    style.width = node.width > 0.0f ? node.width : 0.0f;
    style.height = node.height > 0.0f ? node.height : 0.0f;
    if (IsContainerKind(node.kind)) {
        style.direction = node.kind == ModWidgetKind::Flow ? FlexDirection::Row : FlexDirection::Column;
        style.padding = kContainerPadding;
        style.gap = kContainerGap;
        if (style.height <= 0.0f) style.flex_grow = 1.0f;
    } else if (style.height <= 0.0f) {
        style.height = kDefaultLeafHeight;
    }
    return style;
}

void BuildChildLists(core::Span<const ModWidgetNode> accepted, std::vector<std::vector<core::usize>>& children_of,
                     std::vector<core::usize>& top_level) {
    const core::usize count = accepted.size();
    children_of.assign(count, {});
    top_level.clear();

    ankerl::unordered_dense::map<WidgetLookupKey, core::usize, WidgetLookupKeyHash> index_by_key;
    index_by_key.reserve(count);
    for (core::usize i = 0u; i < count; ++i) {
        if (!accepted[i].id.empty()) {
            index_by_key.emplace(WidgetLookupKey{accepted[i].owner_pack, accepted[i].id}, i);
        }
    }

    for (core::usize i = 0u; i < count; ++i) {
        const ModWidgetNode& node = accepted[i];
        if (node.parent_id.empty()) {
            top_level.push_back(i);
            continue;
        }
        const auto it = index_by_key.find(WidgetLookupKey{node.owner_pack, node.parent_id});
        if (it == index_by_key.end() || it->second == i || !IsContainerKind(accepted[it->second].kind)) {
            top_level.push_back(i);
            continue;
        }
        children_of[it->second].push_back(i);
    }
}

[[nodiscard]] UINode BuildUINode(core::usize idx, core::Span<const ModWidgetNode> accepted,
                                 const std::vector<std::vector<core::usize>>& children_of,
                                 std::vector<core::u8>& visiting, core::u32 depth) {
    UINode ui{};
    ui.id = core::StrID{accepted[idx].id};
    ui.style = StyleForWidget(accepted[idx]);
    if (depth >= kMaxLayoutDepth || visiting[idx] != 0u) return ui;

    visiting[idx] = 1u;
    for (const core::usize child_idx : children_of[idx]) {
        if (visiting[child_idx] != 0u) continue;
        ui.children.push_back(BuildUINode(child_idx, accepted, children_of, visiting, depth + 1u));
    }
    visiting[idx] = 0u;
    return ui;
}

void PushLabelHelper(ArenaUIDrawList& draw_list, const UIRect& rect, core::StrView text, const Vec4& color,
                     core::u32 layer) {
    if (text.empty()) return;
    const core::StrView copied = draw_list.CopyText(text);
    if (copied.empty()) return;
    const UIRect text_rect{rect.x + kLabelPaddingX, rect.y, std::max(0.0f, rect.w - 2.0f * kLabelPaddingX), rect.h};
    (void)draw_list.PushLabel(UIDrawLabel{
        .rect = text_rect,
        .rgba = color,
        .layer = layer,
        .font_scale = 1.0f,
        .text = copied,
    });
}

void DrawFocusRing(ArenaUIDrawList& draw_list, const UIRect& rect, core::u32 layer) {
    constexpr core::f32 kRingPx = 1.0f;
    if (rect.w <= 0.0f || rect.h <= 0.0f) return;
    (void)draw_list.PushQuad(
        UIDrawQuad{.rect = UIRect{rect.x, rect.y, rect.w, kRingPx}, .rgba = kFocusRingColor, .layer = layer});
    (void)draw_list.PushQuad(UIDrawQuad{
        .rect = UIRect{rect.x, rect.y + rect.h - kRingPx, rect.w, kRingPx}, .rgba = kFocusRingColor, .layer = layer});
    (void)draw_list.PushQuad(
        UIDrawQuad{.rect = UIRect{rect.x, rect.y, kRingPx, rect.h}, .rgba = kFocusRingColor, .layer = layer});
    (void)draw_list.PushQuad(UIDrawQuad{
        .rect = UIRect{rect.x + rect.w - kRingPx, rect.y, kRingPx, rect.h}, .rgba = kFocusRingColor, .layer = layer});
}

void DrawBarWidget(const ModWidgetNode& node, const UIRect& rect, core::u32 layer, bool with_thumb, bool focused,
                   ArenaUIDrawList& draw_list) {
    const core::f32 ratio = NormalizedRatio(node.value, node.min_value, node.max_value);
    (void)draw_list.PushQuad(UIDrawQuad{.rect = rect, .rgba = kTrackBgColor, .layer = layer});
    const UIRect fill_rect{rect.x, rect.y, rect.w * ratio, rect.h};
    const Vec4 fill_color = with_thumb ? kSliderFillColor : kProgressFillColor;
    if (fill_rect.w > 0.0f) {
        (void)draw_list.PushQuad(UIDrawQuad{.rect = fill_rect, .rgba = fill_color, .layer = layer + 1u});
    }
    if (with_thumb) {
        const core::f32 thumb_x = std::clamp(rect.x + fill_rect.w - (kSliderThumbWidth * 0.5f), rect.x,
                                             std::max(rect.x, rect.x + rect.w - kSliderThumbWidth));
        const UIRect thumb_rect{thumb_x, rect.y, std::min(kSliderThumbWidth, rect.w), rect.h};
        (void)draw_list.PushQuad(UIDrawQuad{.rect = thumb_rect, .rgba = kThumbColor, .layer = layer + 1u});
        if (focused && node.enabled) DrawFocusRing(draw_list, rect, layer + 1u);
    }
    PushLabelHelper(draw_list, rect, node.caption, node.enabled ? kTextColor : kTextDisabledColor, layer + 1u);
}

} // namespace internal

core::u64 ModGuiRenderer::ActiveGeneration(core::StrView owner_pack) const noexcept {
    const core::StrID key{owner_pack};
    const auto it = std::ranges::find(m_owner_generations, key, &OwnerGeneration::pack_key);
    return it == m_owner_generations.end() ? kBuiltinOverlayGeneration : it->generation;
}

void ModGuiRenderer::RecordGeneration(core::StrView owner_pack, core::u64 generation) {
    const core::StrID key{owner_pack};
    const auto it = std::ranges::find(m_owner_generations, key, &OwnerGeneration::pack_key);
    if (it != m_owner_generations.end()) {
        it->generation = std::max(it->generation, generation);
        return;
    }
    m_owner_generations.push_back(OwnerGeneration{key, generation});
}

bool ModGuiRenderer::IsOwnerCurrent(core::StrView owner_pack, core::u64 generation) const noexcept {
    return generation >= ActiveGeneration(owner_pack);
}

bool ModGuiRenderer::IsEventCurrent(const ModWidgetEvent& event) const noexcept {
    return IsOwnerCurrent(event.owner_pack, event.generation);
}

void ModGuiRenderer::SyncOverlays(core::Span<const ModWidgetNode> accepted, OverlayStack& overlays) {
    std::vector<SyncedOverlay> next_overlays;
    core::i32 suborder = 0;

    for (const ModWidgetNode& node : accepted) {
        const auto existing = std::ranges::find(next_overlays, node.owner_pack, &SyncedOverlay::owner_pack);
        if (existing != next_overlays.end()) continue;

        const core::u32 pack_id = OwnerPackIdFromName(node.owner_pack);
        core::Str overlay_id = internal::MakeOverlayId(node.owner_pack);
        (void)overlays.PushOverlay(OverlayEntry{
            .id = overlay_id,
            .band = OverlayBand::ModWidgets,
            .owner_pack_id = pack_id,
            .generation = node.generation,
            .suborder = suborder++,
            .visible = true,
            .blocks_lower_input = false,
        });
        next_overlays.push_back(SyncedOverlay{
            .overlay_id = std::move(overlay_id),
            .owner_pack = node.owner_pack,
            .owner_pack_id = pack_id,
            .generation = node.generation,
        });
    }

    for (const SyncedOverlay& prev : m_synced_overlays) {
        const auto still_active = std::ranges::find(next_overlays, prev.overlay_id, &SyncedOverlay::overlay_id);
        if (still_active == next_overlays.end()) {
            (void)overlays.RemoveOverlay(prev.overlay_id);
        }
    }
    m_synced_overlays = std::move(next_overlays);
}

void ModGuiRenderer::EmitSingleWidget(const ModWidgetNode& node, const UIRect& rect, core::u32 layer, bool focused,
                                      ArenaUIDrawList& draw_list) {
    switch (node.kind) {
    case ModWidgetKind::Frame:
    case ModWidgetKind::Flow:
        (void)draw_list.PushQuad(UIDrawQuad{.rect = rect, .rgba = internal::kPanelBgColor, .layer = layer});
        internal::PushLabelHelper(draw_list, rect, node.caption, internal::kTextColor, layer + 1u);
        return;
    case ModWidgetKind::Table:
        (void)draw_list.PushQuad(UIDrawQuad{.rect = rect, .rgba = internal::kTableBgColor, .layer = layer});
        internal::PushLabelHelper(draw_list, rect, node.caption, internal::kTextColor, layer + 1u);
        return;
    case ModWidgetKind::ScrollPane: {
        (void)draw_list.PushQuad(UIDrawQuad{.rect = rect, .rgba = internal::kPanelBgColor, .layer = layer});
        const core::f32 bar_w = std::min(internal::kScrollBarWidth, rect.w);
        if (bar_w > 0.0f) {
            const UIRect bar_rect{rect.x + rect.w - bar_w, rect.y, bar_w, rect.h};
            (void)draw_list.PushQuad(
                UIDrawQuad{.rect = bar_rect, .rgba = internal::kScrollTrackColor, .layer = layer + 1u});
        }
        return;
    }
    case ModWidgetKind::Label:
        internal::PushLabelHelper(draw_list, rect, node.caption,
                                  node.enabled ? internal::kTextColor : internal::kTextDisabledColor, layer);
        return;
    case ModWidgetKind::Button: {
        Vec4 bg = internal::kButtonBgColor;
        if (!node.enabled) {
            bg = internal::kButtonDisabledColor;
        } else if (focused) {
            bg = internal::kButtonFocusColor;
        }
        (void)draw_list.PushQuad(UIDrawQuad{.rect = rect, .rgba = bg, .layer = layer});
        if (focused && node.enabled) internal::DrawFocusRing(draw_list, rect, layer + 1u);
        internal::PushLabelHelper(draw_list, rect, node.caption,
                                  node.enabled ? internal::kTextColor : internal::kTextDisabledColor, layer + 1u);
        return;
    }
    case ModWidgetKind::Slider:
        internal::DrawBarWidget(node, rect, layer, true, focused, draw_list);
        return;
    case ModWidgetKind::ProgressBar:
        internal::DrawBarWidget(node, rect, layer, false, false, draw_list);
        return;
    }
}

void ModGuiRenderer::EmitDrawCommands(const UINode& root, core::Span<const ModWidgetNode> accepted,
                                      const std::vector<std::vector<core::usize>>& children_of,
                                      const std::vector<core::usize>& top_level, ArenaUIDrawList& draw_list) {
    const core::u32 base_layer = OverlayBandBaseLayer(OverlayBand::ModWidgets);

    const auto emit_recursive = [&](auto&& self, const UINode& ui_node, core::usize widget_idx,
                                    core::u32 depth) -> void {
        const ModWidgetNode& node = accepted[widget_idx];
        const bool focused = !m_focused_id.empty() && m_focused_id == node.id && m_focused_owner == node.owner_pack &&
                             m_focused_gen == node.generation;
        const core::u32 layer = base_layer + (depth * internal::kLayerStepPerDepth);
        EmitSingleWidget(node, ui_node.computed, layer, focused, draw_list);

        m_widgets.push_back(RenderedWidget{
            .id = node.id,
            .owner_pack = node.owner_pack,
            .generation = node.generation,
            .kind = node.kind,
            .rect = ui_node.computed,
            .value = internal::ClampFiniteValue(node.value, node.min_value, node.max_value),
            .min_value = node.min_value,
            .max_value = std::max(node.min_value, node.max_value),
            .visible = node.visible,
            .enabled = node.enabled,
        });

        const core::usize child_count = std::min(ui_node.children.size(), children_of[widget_idx].size());
        for (core::usize i = 0u; i < child_count; ++i) {
            self(self, ui_node.children[i], children_of[widget_idx][i], depth + 1u);
        }
    };

    const core::usize root_children = std::min(root.children.size(), top_level.size());
    for (core::usize i = 0u; i < root_children; ++i) {
        emit_recursive(emit_recursive, root.children[i], top_level[i], 0u);
    }
}

void ModGuiRenderer::LayoutAndRender(core::Span<const ModWidgetNode> widgets, core::f32 viewport_w,
                                     core::f32 viewport_h, OverlayStack& overlays, ArenaUIDrawList& draw_list) {
    // Advance owner generations to the newest seen in this batch before filtering stale nodes.
    for (const ModWidgetNode& node : widgets) {
        if (!node.visible) continue;
        RecordGeneration(node.owner_pack, node.generation);
    }

    std::vector<ModWidgetNode> accepted;
    accepted.reserve(widgets.size());
    for (const ModWidgetNode& node : widgets) {
        if (!node.visible || !IsOwnerCurrent(node.owner_pack, node.generation)) continue;
        accepted.push_back(node);
    }

    SyncOverlays(accepted, overlays);
    m_input_allowed = overlays.CanReceiveInput(OverlayBand::ModWidgets);

    m_widgets.clear();
    m_widgets.reserve(accepted.size());

    if (accepted.empty()) {
        m_focused_id.clear();
        m_drag_id.clear();
        return;
    }

    std::vector<std::vector<core::usize>> children_of;
    std::vector<core::usize> top_level;
    internal::BuildChildLists(accepted, children_of, top_level);

    UINode root{};
    root.style.direction = FlexDirection::Column;
    root.style.padding = internal::kRootPadding;
    root.style.gap = internal::kRootGap;

    std::vector<core::u8> visiting(accepted.size(), 0u);
    root.children.reserve(top_level.size());
    for (const core::usize idx : top_level) {
        root.children.push_back(internal::BuildUINode(idx, accepted, children_of, visiting, 0u));
    }

    ComputeFlexboxLayout(root, std::max(0.0f, viewport_w), std::max(0.0f, viewport_h));
    EmitDrawCommands(root, accepted, children_of, top_level, draw_list);

    if (!m_focused_id.empty() && !FindFocusableIndex(m_focused_id).has_value()) {
        m_focused_id.clear();
        m_focused_owner.clear();
        m_focused_gen = kBuiltinOverlayGeneration;
    }
    if (!m_drag_id.empty() && FindWidgetMutable(m_drag_id) == nullptr) {
        HandlePointerUp();
    }
}

void ModGuiRenderer::InvalidateOwner(core::StrView owner_pack, core::u64 new_generation, OverlayStack* overlays) {
    RecordGeneration(owner_pack, new_generation);
    const core::u64 active_gen = ActiveGeneration(owner_pack);

    std::erase_if(m_widgets, [owner_pack, active_gen](const RenderedWidget& widget) noexcept {
        return widget.owner_pack == owner_pack && widget.generation < active_gen;
    });

    if (m_focused_owner == owner_pack && m_focused_gen < active_gen) {
        m_focused_id.clear();
        m_focused_owner.clear();
        m_focused_gen = kBuiltinOverlayGeneration;
    }
    if (m_drag_owner == owner_pack && m_drag_gen < active_gen) {
        HandlePointerUp();
    }

    if (overlays != nullptr) {
        std::erase_if(m_synced_overlays, [owner_pack, active_gen, overlays](const SyncedOverlay& entry) {
            if (entry.owner_pack == owner_pack && entry.generation < active_gen) {
                (void)overlays->RemoveByOwner(entry.owner_pack_id, entry.generation);
                return true;
            }
            return false;
        });
    }
}

const ModGuiRenderer::RenderedWidget* ModGuiRenderer::FindWidgetMutable(core::StrView widget_id) const noexcept {
    const auto it = std::ranges::find(m_widgets, widget_id, &RenderedWidget::id);
    return it == m_widgets.end() ? nullptr : &*it;
}

ModGuiRenderer::RenderedWidget* ModGuiRenderer::FindWidgetMutable(core::StrView widget_id) noexcept {
    const auto it = std::ranges::find(m_widgets, widget_id, &RenderedWidget::id);
    return it == m_widgets.end() ? nullptr : &*it;
}

core::Opt<core::usize> ModGuiRenderer::FindFocusableIndex(core::StrView widget_id) const noexcept {
    for (core::usize i = 0u; i < m_widgets.size(); ++i) {
        const RenderedWidget& w = m_widgets[i];
        if (w.id == widget_id && w.visible && w.enabled && internal::IsInteractiveKind(w.kind) &&
            IsOwnerCurrent(w.owner_pack, w.generation)) {
            return i;
        }
    }
    return std::nullopt;
}

core::Opt<ModWidgetEvent> ModGuiRenderer::UpdateSliderFromPointer(RenderedWidget& widget, core::f32 x) noexcept {
    if (widget.rect.w <= 0.0f) return std::nullopt;
    const core::f64 ratio = std::clamp(static_cast<core::f64>((x - widget.rect.x) / widget.rect.w), 0.0, 1.0);
    const core::f64 next_value = internal::ClampFiniteValue(
        widget.min_value + ratio * (widget.max_value - widget.min_value), widget.min_value, widget.max_value);
    widget.value = next_value;
    return ModWidgetEvent{
        .kind = ModWidgetEventKind::ValueChanged,
        .widget_id = widget.id,
        .owner_pack = widget.owner_pack,
        .generation = widget.generation,
        .numeric_value = next_value,
    };
}

core::Opt<ModWidgetEvent> ModGuiRenderer::HandlePointerDown(core::f32 x, core::f32 y) {
    if (!m_input_allowed) return std::nullopt;

    for (RenderedWidget& w : std::ranges::reverse_view(m_widgets)) {
        if (!w.visible || !w.enabled || !internal::IsInteractiveKind(w.kind)) continue;
        if (!IsOwnerCurrent(w.owner_pack, w.generation)) continue;
        if (!internal::PointInRect(w.rect, x, y)) continue;

        m_focused_id = w.id;
        m_focused_owner = w.owner_pack;
        m_focused_gen = w.generation;

        if (w.kind == ModWidgetKind::Button) {
            HandlePointerUp();
            return ModWidgetEvent{
                .kind = ModWidgetEventKind::Click,
                .widget_id = w.id,
                .owner_pack = w.owner_pack,
                .generation = w.generation,
                .numeric_value = w.value,
            };
        }
        if (w.kind == ModWidgetKind::Slider) {
            m_drag_id = w.id;
            m_drag_owner = w.owner_pack;
            m_drag_gen = w.generation;
            return UpdateSliderFromPointer(w, x);
        }
    }

    HandlePointerUp();
    return std::nullopt;
}

core::Opt<ModWidgetEvent> ModGuiRenderer::HandlePointerMove(core::f32 x, core::f32 /*y*/) {
    if (!m_input_allowed || m_drag_id.empty()) return std::nullopt;
    if (!IsOwnerCurrent(m_drag_owner, m_drag_gen)) {
        HandlePointerUp();
        return std::nullopt;
    }

    for (RenderedWidget& w : m_widgets) {
        if (w.id == m_drag_id && w.owner_pack == m_drag_owner && w.generation == m_drag_gen) {
            if (!w.visible || !w.enabled || w.kind != ModWidgetKind::Slider) {
                HandlePointerUp();
                return std::nullopt;
            }
            return UpdateSliderFromPointer(w, x);
        }
    }

    HandlePointerUp();
    return std::nullopt;
}

void ModGuiRenderer::HandlePointerUp() noexcept {
    m_drag_id.clear();
    m_drag_owner.clear();
    m_drag_gen = kBuiltinOverlayGeneration;
}

void ModGuiRenderer::HandleFocusNext(bool reverse) noexcept {
    std::vector<core::usize> focusable;
    for (core::usize i = 0u; i < m_widgets.size(); ++i) {
        const RenderedWidget& w = m_widgets[i];
        if (w.visible && w.enabled && internal::IsInteractiveKind(w.kind) &&
            IsOwnerCurrent(w.owner_pack, w.generation)) {
            focusable.push_back(i);
        }
    }
    if (focusable.empty()) {
        m_focused_id.clear();
        m_focused_owner.clear();
        m_focused_gen = kBuiltinOverlayGeneration;
        return;
    }

    core::usize pos = 0u;
    if (const core::Opt<core::usize> current = FindFocusableIndex(m_focused_id)) {
        const auto it = std::ranges::find(focusable, *current);
        if (it != focusable.end()) {
            const core::usize cur_pos = static_cast<core::usize>(it - focusable.begin());
            if (reverse) {
                pos = cur_pos == 0u ? focusable.size() - 1u : cur_pos - 1u;
            } else {
                pos = (cur_pos + 1u) % focusable.size();
            }
        }
    }

    const RenderedWidget& target = m_widgets[focusable[pos]];
    m_focused_id = target.id;
    m_focused_owner = target.owner_pack;
    m_focused_gen = target.generation;
}

bool ModGuiRenderer::SetFocus(core::StrView widget_id) noexcept {
    const core::Opt<core::usize> idx = FindFocusableIndex(widget_id);
    if (!idx.has_value()) return false;
    const RenderedWidget& target = m_widgets[*idx];
    m_focused_id = target.id;
    m_focused_owner = target.owner_pack;
    m_focused_gen = target.generation;
    return true;
}

core::Opt<ModWidgetEvent> ModGuiRenderer::HandleConfirm() {
    if (!m_input_allowed || m_focused_id.empty()) return std::nullopt;
    if (!IsOwnerCurrent(m_focused_owner, m_focused_gen)) {
        m_focused_id.clear();
        m_focused_owner.clear();
        m_focused_gen = kBuiltinOverlayGeneration;
        return std::nullopt;
    }
    const core::Opt<core::usize> idx = FindFocusableIndex(m_focused_id);
    if (!idx.has_value()) return std::nullopt;
    const RenderedWidget& w = m_widgets[*idx];
    if (w.kind != ModWidgetKind::Button) return std::nullopt;
    return ModWidgetEvent{
        .kind = ModWidgetEventKind::Click,
        .widget_id = w.id,
        .owner_pack = w.owner_pack,
        .generation = w.generation,
        .numeric_value = w.value,
    };
}

void ModGuiRenderer::Clear(OverlayStack* overlays) {
    if (overlays != nullptr) {
        for (const SyncedOverlay& entry : m_synced_overlays) {
            (void)overlays->RemoveOverlay(entry.overlay_id);
        }
    }
    m_widgets.clear();
    m_synced_overlays.clear();
    m_focused_id.clear();
    m_focused_owner.clear();
    m_focused_gen = kBuiltinOverlayGeneration;
    HandlePointerUp();
}

core::Opt<UIRect> ModGuiRenderer::FindWidgetRect(core::StrView widget_id) const noexcept {
    const RenderedWidget* widget = FindWidgetMutable(widget_id);
    return widget == nullptr ? std::nullopt : core::Opt<UIRect>{widget->rect};
}

core::Opt<core::f64> ModGuiRenderer::WidgetValue(core::StrView widget_id) const noexcept {
    const RenderedWidget* widget = FindWidgetMutable(widget_id);
    return widget == nullptr ? std::nullopt : core::Opt<core::f64>{widget->value};
}

core::StrView ModGuiRenderer::FocusedWidgetId() const noexcept {
    return m_focused_id;
}

} // namespace client::ui
