#pragma once

// Renderer for ModMenuSystem pages: a bounded overlay drawer built only from
// RenderFrameOutput quads and text labels, with no host or game-specific dependencies.

#include <engine/client/mod_menu.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/host_bridge.hpp>

#include <vector>

namespace client {

using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::usize;

// Host layers 0-60 are reserved for campaign imagery and native menus. The mod drawer
// starts above them so its scrim, shapes, and labels stay visible over either.
inline constexpr u32 kModMenuLayerBase = 60u;
inline constexpr u32 kModMenuBackdropLayer = kModMenuLayerBase + 1u;
inline constexpr u32 kModMenuShapeLayer = kModMenuLayerBase + 2u;
inline constexpr u32 kModMenuLabelLayer = kModMenuLayerBase + 3u;

// Appends the mod menu drawer to frame. Existing frame content and the borrowed page/status
// stay untouched; coordinates are physical pixels and output is normalized to the frame.
// Layers above kModMenuLayerBase keep the scrim, shapes, and labels over the host's menus.
void DrawModMenu(sim::RenderFrameOutput& frame, const ModMenuPage& page, StrView status, u32 physical_width,
                 u32 physical_height);

// Retains the prepared drawer across frames. Quads are appended and labels are lent to
// the frame; call reclaim() before the frame's labels are cleared or destroyed so the
// cached label strings return to the view and steady frames allocate nothing.
class ModMenuView {
public:
    ModMenuView() = default;

    // Drops prepared output after open/close/reload.
    void Invalidate() noexcept;

    // Returns any labels currently lent to frame. Validates the tail slice before
    // moving text back; a cleared or foreign frame invalidates the cache instead.
    void Reclaim(sim::RenderFrameOutput& frame) noexcept;

    // Appends the drawer, rebuilding only when page revision, status, or viewport changes.
    // Pages produced outside ModMenuSystem must call invalidate() when replaced.
    void Draw(sim::RenderFrameOutput& frame, const ModMenuPage& page, StrView status, u32 physical_width,
              u32 physical_height);

    [[nodiscard]] bool Prepared() const noexcept { return m_valid; }

private:
    void Rebuild(const ModMenuPage& page, StrView status, u32 physical_width, u32 physical_height);
    void AppendTo(sim::RenderFrameOutput& frame);
    [[nodiscard]] bool MatchesKey(const ModMenuPage& page, StrView status, u32 physical_width,
                                  u32 physical_height) const noexcept;
    [[nodiscard]] bool LabelTailMatches(const sim::RenderFrameOutput& frame, usize start, usize count) const noexcept;
    [[nodiscard]] bool QuadTailMatches(const sim::RenderFrameOutput& frame, usize start, usize count) const noexcept;

    std::vector<sim::RenderQuad2D> m_quads;
    std::vector<sim::RenderLabel> m_labels;
    std::vector<u64> m_label_hashes;
    Str m_status;
    const ModMenuPage* m_page{};
    u64 m_revision = 0;
    u32 m_width = 0;
    u32 m_height = 0;
    usize m_lent_label_count = 0;
    usize m_lent_quad_count = 0;
    bool m_valid = false;
    bool m_lent = false;
};

} // namespace client
