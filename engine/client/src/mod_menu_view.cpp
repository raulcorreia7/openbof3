#include <engine/client/mod_menu_view.hpp>

#include "mod_menu_view/internal.hpp"

#include <utility>

namespace engine::client {

using namespace engine::types;
using engine::core::hash_str64;
using engine::core::Str;
using engine::core::StrView;
using engine::sim::RenderFrameOutput;
using engine::sim::RenderLabel;
using engine::sim::RenderQuad2D;

void ModMenuView::invalidate() noexcept {
    valid_ = false;
    page_ = nullptr;
    revision_ = 0;
    if (lent_) return;
    quads_.clear();
    labels_.clear();
    label_hashes_.clear();
    status_.clear();
}

bool ModMenuView::label_tail_matches(const RenderFrameOutput& frame, usize start, usize count) const noexcept {
    if (labels_.size() != count || label_hashes_.size() != count) return false;
    for (usize i = 0; i < count; ++i) {
        const RenderLabel& live = frame.labels[start + i];
        const RenderLabel& cached = labels_[i];
        if (live.x != cached.x || live.y != cached.y || live.height != cached.height || live.layer != cached.layer ||
            live.rgba.r != cached.rgba.r || live.rgba.g != cached.rgba.g || live.rgba.b != cached.rgba.b ||
            live.rgba.a != cached.rgba.a ||
            hash_str64(StrView{live.text.data(), live.text.size()}) != label_hashes_[i]) {
            return false;
        }
    }
    return true;
}

bool ModMenuView::quad_tail_matches(const RenderFrameOutput& frame, usize start, usize count) const noexcept {
    if (quads_.size() != count) return false;
    for (usize i = 0; i < count; ++i) {
        const RenderQuad2D& live = frame.quads[start + i];
        const RenderQuad2D& cached = quads_[i];
        if (live.x != cached.x || live.y != cached.y || live.w != cached.w || live.h != cached.h ||
            live.depth != cached.depth || live.layer != cached.layer || live.blend != cached.blend ||
            live.rgba.r != cached.rgba.r || live.rgba.g != cached.rgba.g || live.rgba.b != cached.rgba.b ||
            live.rgba.a != cached.rgba.a) {
            return false;
        }
    }
    return true;
}

void ModMenuView::reclaim(RenderFrameOutput& frame) noexcept {
    if (!lent_) return;
    const usize label_count = lent_label_count_;
    const usize quad_count = lent_quad_count_;
    lent_ = false;
    lent_label_count_ = 0;
    lent_quad_count_ = 0;
    if (labels_.size() != label_count || quads_.size() != quad_count || frame.labels.size() < label_count ||
        frame.quads.size() < quad_count) {
        valid_ = false;
        return;
    }

    const usize label_start = frame.labels.size() - label_count;
    const usize quad_start = frame.quads.size() - quad_count;
    if (!label_tail_matches(frame, label_start, label_count) || !quad_tail_matches(frame, quad_start, quad_count)) {
        valid_ = false;
        return;
    }

    for (usize i = 0; i < label_count; ++i) labels_[i].text = std::move(frame.labels[label_start + i].text);
    if (label_count > 0u) frame.labels.resize(label_start);
    if (quad_count > 0u) frame.quads.resize(quad_start);
}

bool ModMenuView::matches_key(const ModMenuPage& page, StrView status, u32 physical_width,
                              u32 physical_height) const noexcept {
    return valid_ && page_ == &page && revision_ != 0 && revision_ == page.revision && width_ == physical_width &&
           height_ == physical_height && StrView{status_.data(), status_.size()} == status;
}

void ModMenuView::rebuild(const ModMenuPage& page, StrView status, u32 physical_width, u32 physical_height) {
    quads_.clear();
    labels_.clear();
    label_hashes_.clear();
    if (status.empty()) {
        status_.clear();
    } else if (StrView{status_.data(), status_.size()} != status) {
        status_.assign(status.data(), status.size());
    }
    detail::build_mod_menu_draw_list(quads_, labels_, page, status, physical_width, physical_height);
    label_hashes_.reserve(labels_.size());
    for (const RenderLabel& label : labels_) {
        label_hashes_.push_back(hash_str64(StrView{label.text.data(), label.text.size()}));
    }
    page_ = &page;
    revision_ = page.revision;
    width_ = physical_width;
    height_ = physical_height;
    valid_ = true;
}

void ModMenuView::append_to(RenderFrameOutput& frame) {
    frame.quads.insert(frame.quads.end(), quads_.begin(), quads_.end());
    for (RenderLabel& label : labels_) frame.labels.push_back(std::move(label));
    lent_label_count_ = labels_.size();
    lent_quad_count_ = quads_.size();
    lent_ = lent_label_count_ > 0u || lent_quad_count_ > 0u;
}

void ModMenuView::draw(RenderFrameOutput& frame, const ModMenuPage& page, StrView status, u32 physical_width,
                       u32 physical_height) {
    if (lent_) reclaim(frame);
    if (!matches_key(page, status, physical_width, physical_height)) {
        rebuild(page, status, physical_width, physical_height);
    }
    append_to(frame);
}

} // namespace engine::client
