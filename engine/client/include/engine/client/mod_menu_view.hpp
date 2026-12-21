#pragma once

// Renderer for ModMenuController pages: a bounded overlay drawer built only from
// RenderFrameOutput quads and text labels, with no host or game-specific dependencies.

#include <engine/client/mod_menu.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/host_bridge.hpp>

#include <vector>

namespace engine::client {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

// Host layers 0-60 are reserved for campaign imagery and native menus. The mod drawer
// starts above them so its scrim, shapes, and labels stay visible over either.
inline constexpr u32 kModMenuLayerBase = 60u;
inline constexpr u32 kModMenuBackdropLayer = kModMenuLayerBase + 1u;
inline constexpr u32 kModMenuShapeLayer = kModMenuLayerBase + 2u;
inline constexpr u32 kModMenuLabelLayer = kModMenuLayerBase + 3u;

// Appends the mod menu drawer to frame. Existing frame content and the borrowed page/status
// stay untouched; coordinates are physical pixels and output is normalized to the frame.
// Layers above kModMenuLayerBase keep the scrim, shapes, and labels over the host's menus.
void draw_mod_menu(engine::sim::RenderFrameOutput& frame, const ModMenuPage& page, StrView status, u32 physical_width,
                   u32 physical_height);

// Retains the prepared drawer across frames. Quads are appended and labels are lent to
// the frame; call reclaim() before the frame's labels are cleared or destroyed so the
// cached label strings return to the view and steady frames allocate nothing.
class ModMenuView {
public:
    ModMenuView() = default;

    // Drops prepared output after open/close/reload.
    void invalidate() noexcept;

    // Returns any labels currently lent to frame. Validates the tail slice before
    // moving text back; a cleared or foreign frame invalidates the cache instead.
    void reclaim(engine::sim::RenderFrameOutput& frame) noexcept;

    // Appends the drawer, rebuilding only when page revision, status, or viewport changes.
    // Pages produced outside ModMenuController must call invalidate() when replaced.
    void draw(engine::sim::RenderFrameOutput& frame, const ModMenuPage& page, StrView status, u32 physical_width,
              u32 physical_height);

    [[nodiscard]] bool prepared() const noexcept { return valid_; }

private:
    void rebuild(const ModMenuPage& page, StrView status, u32 physical_width, u32 physical_height);
    void append_to(engine::sim::RenderFrameOutput& frame);
    [[nodiscard]] bool matches_key(const ModMenuPage& page, StrView status, u32 physical_width,
                                   u32 physical_height) const noexcept;
    [[nodiscard]] bool label_tail_matches(const engine::sim::RenderFrameOutput& frame, usize start,
                                          usize count) const noexcept;
    [[nodiscard]] bool quad_tail_matches(const engine::sim::RenderFrameOutput& frame, usize start,
                                         usize count) const noexcept;

    std::vector<engine::sim::RenderQuad2D> quads_;
    std::vector<engine::sim::RenderLabel> labels_;
    std::vector<u64> label_hashes_;
    Str status_;
    const ModMenuPage* page_{};
    u64 revision_ = 0;
    u32 width_ = 0;
    u32 height_ = 0;
    usize lent_label_count_ = 0;
    usize lent_quad_count_ = 0;
    bool valid_ = false;
    bool lent_ = false;
};

} // namespace engine::client
