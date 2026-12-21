#pragma once

#include <engine/client/mod_menu_view.hpp>

#include <array>
#include <vector>

namespace engine::client::detail {

[[nodiscard]] f32 measure_text(StrView text, f32 font_px) noexcept;
[[nodiscard]] Str fit_text(StrView text, f32 max_px, f32 font_px);
[[nodiscard]] f32 centered_text_y(f32 center_y, f32 font_px) noexcept;

struct HintPlacement {
    StrView text;
    f32 x = 0.0f;
    f32 max_width = 0.0f;
    usize line = 0u;
    bool group = false;
};

inline constexpr usize kHintTokenCount = 9u;

struct HintLayout {
    std::array<HintPlacement, kHintTokenCount> items{};
    usize item_count = 0u;
    usize line_count = 0u;
};

struct DrawerMetrics {
    f32 width = 0.0f;
    f32 height = 0.0f;
    f32 scale = 1.0f;
    f32 margin = 0.0f;
    f32 drawer_x = 0.0f;
    f32 drawer_y = 0.0f;
    f32 drawer_w = 0.0f;
    f32 drawer_h = 0.0f;
    f32 px = 0.0f;
    f32 py = 0.0f;
    f32 pw = 0.0f;
    f32 ph = 0.0f;
    f32 pad = 0.0f;
    f32 cx0 = 0.0f;
    f32 cy0 = 0.0f;
    f32 cx1 = 0.0f;
    f32 cy1 = 0.0f;
    f32 cw = 0.0f;
    f32 ch = 0.0f;
    f32 gap = 0.0f;
    f32 row_pad = 0.0f;
    f32 title_px = 0.0f;
    f32 header_h = 0.0f;
    f32 badge_px = 0.0f;
    f32 status_px = 0.0f;
    f32 status_h = 0.0f;
    f32 hint_px = 0.0f;
    f32 hint_line_h = 0.0f;
    f32 footer_h = 0.0f;
    f32 footer_gap = 0.0f;
    f32 accent_h = 0.0f;
    HintLayout hints{};
};

bool init_metrics(f32 width, f32 height, DrawerMetrics& m) noexcept;
void fit_metrics(DrawerMetrics& m, bool has_status) noexcept;

void build_mod_menu_draw_list(std::vector<sim::RenderQuad2D>& quads, std::vector<sim::RenderLabel>& labels,
                              const ModMenuPage& page, StrView status, u32 physical_width, u32 physical_height);

} // namespace engine::client::detail
