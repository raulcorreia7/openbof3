#include <engine/client/mod_menu_view.hpp>

#include "mod_menu_view/internal.hpp"

#include <utility>

namespace client {

using namespace core;
using core::HashStr64;
using core::Str;
using core::StrView;
using sim::RenderFrameOutput;
using sim::RenderLabel;
using sim::RenderQuad2D;

void ModMenuView::Invalidate() noexcept {
    m_valid = false;
    m_page = nullptr;
    m_revision = 0;
    if (m_lent) return;
    m_quads.clear();
    m_labels.clear();
    m_label_hashes.clear();
    m_status.clear();
}

bool ModMenuView::LabelTailMatches(const RenderFrameOutput& frame, usize start, usize count) const noexcept {
    if (m_labels.size() != count || m_label_hashes.size() != count) return false;
    for (usize i = 0; i < count; ++i) {
        const RenderLabel& live = frame.labels[start + i];
        const RenderLabel& cached = m_labels[i];
        if (live.x != cached.x || live.y != cached.y || live.height != cached.height || live.layer != cached.layer ||
            live.rgba.r != cached.rgba.r || live.rgba.g != cached.rgba.g || live.rgba.b != cached.rgba.b ||
            live.rgba.a != cached.rgba.a ||
            HashStr64(StrView{live.text.data(), live.text.size()}) != m_label_hashes[i]) {
            return false;
        }
    }
    return true;
}

bool ModMenuView::QuadTailMatches(const RenderFrameOutput& frame, usize start, usize count) const noexcept {
    if (m_quads.size() != count) return false;
    for (usize i = 0; i < count; ++i) {
        const RenderQuad2D& live = frame.quads[start + i];
        const RenderQuad2D& cached = m_quads[i];
        if (live.x != cached.x || live.y != cached.y || live.w != cached.w || live.h != cached.h ||
            live.depth != cached.depth || live.layer != cached.layer || live.blend != cached.blend ||
            live.rgba.r != cached.rgba.r || live.rgba.g != cached.rgba.g || live.rgba.b != cached.rgba.b ||
            live.rgba.a != cached.rgba.a) {
            return false;
        }
    }
    return true;
}

void ModMenuView::Reclaim(RenderFrameOutput& frame) noexcept {
    if (!m_lent) return;
    const usize label_count = m_lent_label_count;
    const usize quad_count = m_lent_quad_count;
    m_lent = false;
    m_lent_label_count = 0;
    m_lent_quad_count = 0;
    if (m_labels.size() != label_count || m_quads.size() != quad_count || frame.labels.size() < label_count ||
        frame.quads.size() < quad_count) {
        m_valid = false;
        return;
    }

    const usize label_start = frame.labels.size() - label_count;
    const usize quad_start = frame.quads.size() - quad_count;
    if (!LabelTailMatches(frame, label_start, label_count) || !QuadTailMatches(frame, quad_start, quad_count)) {
        m_valid = false;
        return;
    }

    for (usize i = 0; i < label_count; ++i) m_labels[i].text = std::move(frame.labels[label_start + i].text);
    if (label_count > 0u) frame.labels.resize(label_start);
    if (quad_count > 0u) frame.quads.resize(quad_start);
}

bool ModMenuView::MatchesKey(const ModMenuPage& page, StrView status, u32 physical_width,
                             u32 physical_height) const noexcept {
    return m_valid && m_page == &page && m_revision != 0 && m_revision == page.revision && m_width == physical_width &&
           m_height == physical_height && StrView{m_status.data(), m_status.size()} == status;
}

void ModMenuView::Rebuild(const ModMenuPage& page, StrView status, u32 physical_width, u32 physical_height) {
    m_quads.clear();
    m_labels.clear();
    m_label_hashes.clear();
    if (status.empty()) {
        m_status.clear();
    } else if (StrView{m_status.data(), m_status.size()} != status) {
        m_status.assign(status.data(), status.size());
    }
    detail::BuildModMenuDrawList(m_quads, m_labels, page, status, physical_width, physical_height);
    m_label_hashes.reserve(m_labels.size());
    for (const RenderLabel& label : m_labels) {
        m_label_hashes.push_back(HashStr64(StrView{label.text.data(), label.text.size()}));
    }
    m_page = &page;
    m_revision = page.revision;
    m_width = physical_width;
    m_height = physical_height;
    m_valid = true;
}

void ModMenuView::AppendTo(RenderFrameOutput& frame) {
    frame.quads.insert(frame.quads.end(), m_quads.begin(), m_quads.end());
    for (RenderLabel& label : m_labels) frame.labels.push_back(std::move(label));
    m_lent_label_count = m_labels.size();
    m_lent_quad_count = m_quads.size();
    m_lent = m_lent_label_count > 0u || m_lent_quad_count > 0u;
}

void ModMenuView::Draw(RenderFrameOutput& frame, const ModMenuPage& page, StrView status, u32 physical_width,
                       u32 physical_height) {
    if (m_lent) Reclaim(frame);
    if (!MatchesKey(page, status, physical_width, physical_height)) {
        Rebuild(page, status, physical_width, physical_height);
    }
    AppendTo(frame);
}

} // namespace client
