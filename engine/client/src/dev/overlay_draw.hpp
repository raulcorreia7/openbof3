#pragma once

#include <engine/base/math.hpp>
#include <engine/base/scalars.hpp>
#include <engine/base/strings.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <utility>
#include <vector>

namespace client::detail {

inline constexpr core::f32 kMinOverlayLabelHeight = 0.005f;
inline constexpr core::f32 kMaxOverlayLabelHeight = 0.1f;
inline constexpr core::u32 kDefaultOverlayLayerSpan = 10u;

inline void PushQuad(sim::RenderFrameOutput& frame, core::f32 x, core::f32 y, core::f32 w, core::f32 h, core::Vec4 rgba,
                     core::u32 layer) {
    sim::RenderQuad2D q{};
    q.x = std::clamp(x, 0.0f, 1.0f);
    q.y = std::clamp(y, 0.0f, 1.0f);
    q.w = std::clamp(w, 0.0f, 1.0f - q.x);
    q.h = std::clamp(h, 0.0f, 1.0f - q.y);
    q.rgba = rgba;
    q.layer = layer;
    q.blend = sim::BlendMode::Alpha;
    frame.quads.push_back(q);
}

inline void PushLabel(sim::RenderFrameOutput& frame, core::f32 x, core::f32 y, core::f32 height, core::Str text,
                      core::Vec4 rgba, core::u32 layer) {
    if (text.empty()) return;
    sim::RenderLabel lbl{};
    lbl.x = std::clamp(x, 0.0f, 1.0f);
    lbl.height = std::clamp(height, kMinOverlayLabelHeight, kMaxOverlayLabelHeight);
    lbl.y = std::clamp(y, 0.0f, 1.0f - lbl.height);
    lbl.text = std::move(text);
    lbl.rgba = rgba;
    lbl.layer = layer;
    frame.labels.push_back(std::move(lbl));
}

template <class Item>
inline void ReclaimTailInLayerRange(std::vector<Item>& items, core::usize count, core::u32 layer_base,
                                    core::u32 layer_span) noexcept {
    if (items.size() < count) return;
    const core::usize start = items.size() - count;
    for (core::usize i = start; i < items.size(); ++i) {
        if (items[i].layer < layer_base || items[i].layer >= layer_base + layer_span) return;
    }
    items.resize(start);
}

inline void ReclaimOverlay(sim::RenderFrameOutput& frame, bool& lent, core::usize& lent_quad_count,
                           core::usize& lent_label_count, core::u32 layer_base,
                           core::u32 layer_span = kDefaultOverlayLayerSpan) noexcept {
    if (!lent) return;
    const core::usize q_count = lent_quad_count;
    const core::usize l_count = lent_label_count;
    lent = false;
    lent_quad_count = 0u;
    lent_label_count = 0u;

    ReclaimTailInLayerRange(frame.quads, q_count, layer_base, layer_span);
    ReclaimTailInLayerRange(frame.labels, l_count, layer_base, layer_span);
}

} // namespace client::detail
