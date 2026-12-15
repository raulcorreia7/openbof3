#include <engine/client/ui.hpp>

#include <algorithm>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb-ft.h>
#include <hb.h>

#if defined(ENGINE_HAS_SDL3)
#  include <SDL3/SDL_gamepad.h>
#  include <SDL3/SDL_init.h>
#endif

#include <cmath>

namespace engine::client {

namespace {

[[nodiscard]] f32 clamp_dim(f32 val, f32 min_v, f32 max_v) noexcept {
    if (min_v > 0.0f && val < min_v) val = min_v;
    if (max_v > 0.0f && val > max_v) val = max_v;
    return std::max(0.0f, val);
}

void layout_node(UiNode& node, f32 x, f32 y, f32 avail_w, f32 avail_h) {
    f32 w = node.style.width > 0.0f ? std::min(node.style.width, avail_w) : avail_w;
    f32 h = node.style.height > 0.0f ? std::min(node.style.height, avail_h) : avail_h;

    if (node.style.aspect_ratio > 0.0f) {
        if (node.style.width > 0.0f && node.style.height <= 0.0f) {
            h = w / node.style.aspect_ratio;
        } else if (node.style.height > 0.0f && node.style.width <= 0.0f) {
            w = h * node.style.aspect_ratio;
        }
    }

    w = clamp_dim(w, node.style.min_width,
                  node.style.max_width > 0.0f ? std::min(node.style.max_width, avail_w) : avail_w);
    h = clamp_dim(h, node.style.min_height,
                  node.style.max_height > 0.0f ? std::min(node.style.max_height, avail_h) : avail_h);

    node.computed = UiRect{x, y, w, h};
    if (node.children.empty()) return;

    const f32 pad = node.style.padding;
    const f32 inner_x = x + pad;
    const f32 inner_y = y + pad;
    const f32 inner_w = std::max(0.0f, w - 2.0f * pad);
    const f32 inner_h = std::max(0.0f, h - 2.0f * pad);
    const bool is_row = node.style.direction == FlexDirection::Row;
    const f32 main_avail = is_row ? inner_w : inner_h;
    const f32 cross_avail = is_row ? inner_h : inner_w;
    const usize count = node.children.size();
    const f32 total_gap = count > 1 ? node.style.gap * static_cast<f32>(count - 1) : 0.0f;

    f32 fixed_main = 0.0f;
    f32 total_grow = 0.0f;
    std::vector<f32> base_main(count, 0.0f);

    for (usize i = 0; i < count; ++i) {
        const UiStyle& cs = node.children[i].style;
        const f32 basis = is_row ? cs.width : cs.height;
        base_main[i] = basis > 0.0f ? basis : 0.0f;
        fixed_main += base_main[i];
        total_grow += cs.flex_grow;
    }

    const f32 remaining = std::max(0.0f, main_avail - fixed_main - total_gap);
    std::vector<f32> child_main(count, 0.0f);
    f32 sum_main = 0.0f;

    for (usize i = 0; i < count; ++i) {
        const UiStyle& cs = node.children[i].style;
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

    // Shrink proportionally if children overflow main axis
    const f32 max_content_main = std::max(0.0f, main_avail - total_gap);
    if (sum_main > max_content_main && sum_main > 0.0f) {
        const f32 scale = max_content_main / sum_main;
        sum_main = 0.0f;
        for (usize i = 0; i < count; ++i) {
            child_main[i] *= scale;
            sum_main += child_main[i];
        }
    }

    f32 cursor = 0.0f;
    f32 gap = node.style.gap;
    const f32 free_main = std::max(0.0f, main_avail - sum_main - total_gap);
    switch (node.style.justify) {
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

    for (usize i = 0; i < count; ++i) {
        const UiStyle& cs = node.children[i].style;
        const f32 pref_cross = is_row ? cs.height : cs.width;
        f32 child_cross = (node.style.align == FlexAlign::Stretch && pref_cross <= 0.0f)
                              ? cross_avail
                              : std::min(pref_cross > 0.0f ? pref_cross : cross_avail, cross_avail);
        f32 cross_offset = 0.0f;
        if (node.style.align == FlexAlign::Center) {
            cross_offset = (cross_avail - child_cross) * 0.5f;
        } else if (node.style.align == FlexAlign::End) {
            cross_offset = cross_avail - child_cross;
        }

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

// --- TextShaper (HarfBuzz + FreeType2) ---

struct TextShaper::Impl {
    FT_Library ft_lib = nullptr;
    FT_Face ft_face = nullptr;
    hb_font_t* hb_font = nullptr;
    u32 pixel_size = 24;

    Impl() { (void)FT_Init_FreeType(&ft_lib); }

    ~Impl() {
        if (hb_font != nullptr) {
            hb_font_destroy(hb_font);
            hb_font = nullptr;
        }
        if (ft_face != nullptr) {
            FT_Done_Face(ft_face);
            ft_face = nullptr;
        }
        if (ft_lib != nullptr) {
            FT_Done_FreeType(ft_lib);
            ft_lib = nullptr;
        }
    }
};

TextShaper::TextShaper() : impl_(std::make_unique<Impl>()) {}

TextShaper::~TextShaper() = default;

bool TextShaper::load_font_file(StrView ttf_path, u32 pixel_size) {
    if (impl_->ft_lib == nullptr || ttf_path.empty()) return false;

    if (impl_->hb_font != nullptr) {
        hb_font_destroy(impl_->hb_font);
        impl_->hb_font = nullptr;
    }
    if (impl_->ft_face != nullptr) {
        FT_Done_Face(impl_->ft_face);
        impl_->ft_face = nullptr;
    }

    const Str path_str(ttf_path);
    if (FT_New_Face(impl_->ft_lib, path_str.c_str(), 0, &impl_->ft_face) != 0) {
        return false;
    }

    impl_->pixel_size = pixel_size;
    if (FT_Set_Pixel_Sizes(impl_->ft_face, 0, pixel_size) != 0) return false;
    impl_->hb_font = hb_ft_font_create_referenced(impl_->ft_face);
    return impl_->hb_font != nullptr;
}

Opt<GlyphBitmap> TextShaper::rasterize_glyph(u32 glyph_id) const {
    FT_Face face = impl_->ft_face;
    if (face == nullptr || FT_Load_Glyph(face, glyph_id, FT_LOAD_RENDER | FT_LOAD_NO_BITMAP) != 0) {
        return std::nullopt;
    }
    const auto& bitmap = face->glyph->bitmap;
    if (bitmap.pixel_mode != FT_PIXEL_MODE_GRAY) return std::nullopt;

    // The slot belongs to the face and the next glyph load replaces it.
    GlyphBitmap out{face->glyph->bitmap_left, face->glyph->bitmap_top, bitmap.width, bitmap.rows, {}};
    out.coverage.resize(static_cast<usize>(bitmap.width) * bitmap.rows);
    for (u32 y = 0; y < bitmap.rows && bitmap.width > 0; ++y) {
        const auto* row = bitmap.buffer + static_cast<isize>(y) * bitmap.pitch;
        std::copy_n(row, bitmap.width, out.coverage.data() + static_cast<usize>(y) * bitmap.width);
    }
    return out;
}

ShapedRun TextShaper::shape_utf8(StrView utf8_text, bool rtl) const {
    ShapedRun out{};
    out.rtl = rtl;
    if (impl_->hb_font == nullptr || utf8_text.empty()) return out;

    hb_buffer_t* buf = hb_buffer_create();
    hb_buffer_add_utf8(buf, utf8_text.data(), static_cast<int>(utf8_text.size()), 0,
                       static_cast<int>(utf8_text.size()));
    hb_buffer_guess_segment_properties(buf);
    if (rtl) {
        hb_buffer_set_direction(buf, HB_DIRECTION_RTL);
    }

    hb_shape(impl_->hb_font, buf, nullptr, 0);

    unsigned int glyph_count = 0;
    const hb_glyph_info_t* infos = hb_buffer_get_glyph_infos(buf, &glyph_count);
    const hb_glyph_position_t* pos = hb_buffer_get_glyph_positions(buf, &glyph_count);

    out.glyphs.reserve(glyph_count);
    for (unsigned int i = 0; i < glyph_count; ++i) {
        ShapedGlyph g{};
        g.glyph_id = infos[i].codepoint;
        g.cluster = infos[i].cluster;
        g.x_advance = static_cast<f32>(pos[i].x_advance) / 64.0f;
        g.y_advance = static_cast<f32>(pos[i].y_advance) / 64.0f;
        g.x_offset = static_cast<f32>(pos[i].x_offset) / 64.0f;
        g.y_offset = static_cast<f32>(pos[i].y_offset) / 64.0f;

        hb_glyph_extents_t ext{};
        if (hb_font_get_glyph_extents(impl_->hb_font, g.glyph_id, &ext) != 0) {
            g.sdf_width = std::abs(static_cast<f32>(ext.width) / 64.0f);
            g.sdf_height = std::abs(static_cast<f32>(ext.height) / 64.0f);
        }

        out.total_advance_x += g.x_advance;
        out.glyphs.push_back(g);
    }

    hb_buffer_destroy(buf);
    return out;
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
