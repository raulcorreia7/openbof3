#pragma once

// Scriptable Flexbox UI layout engine (4:3 to 32:9 responsive),
// 13-language HarfBuzz + FreeType2 complex shaping + MSDF/SDF glyph metrics + bitmap PNG font support,
// SDL_Gamepad input seam, and DebugHudRegistry.

#include <engine/core/menu_edit.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <functional>
#include <memory>
#include <vector>

namespace engine::client {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrId;
using engine::core::StrView;

enum class FlexDirection : u8 {
    Row = 0,
    Column,
};

enum class FlexJustify : u8 {
    Start = 0,
    Center,
    End,
    SpaceBetween,
};

enum class FlexAlign : u8 {
    Start = 0,
    Center,
    End,
    Stretch,
};

struct UiRect {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;
};

struct UiStyle {
    FlexDirection direction = FlexDirection::Row;
    FlexJustify justify = FlexJustify::Start;
    FlexAlign align = FlexAlign::Stretch;
    f32 width = 0.0f;  // 0 = auto / flex
    f32 height = 0.0f; // 0 = auto / flex
    f32 min_width = 0.0f;
    f32 max_width = 0.0f;
    f32 min_height = 0.0f;
    f32 max_height = 0.0f;
    f32 flex_grow = 0.0f;
    f32 flex_shrink = 1.0f;
    f32 padding = 0.0f;
    f32 gap = 0.0f;
    f32 aspect_ratio = 0.0f; // width / height when > 0
};

struct UiNode {
    StrId id{};
    UiStyle style{};
    UiRect computed{};
    std::vector<UiNode> children;
};

// Computes Flexbox layout for the tree rooted at `root` within [0, viewport_w] x [0, viewport_h].
void compute_flexbox_layout(UiNode& root, f32 viewport_w, f32 viewport_h);

// --- Complex Text Shaping (HarfBuzz + FreeType2 + MSDF/SDF metrics + Bitmap PNG font descriptor) ---

struct ShapedGlyph {
    u32 glyph_id = 0;
    u32 cluster = 0;
    f32 x_advance = 0.0f;
    f32 y_advance = 0.0f;
    f32 x_offset = 0.0f;
    f32 y_offset = 0.0f;
    f32 sdf_width = 0.0f;
    f32 sdf_height = 0.0f;
};

struct ShapedRun {
    std::vector<ShapedGlyph> glyphs;
    f32 total_advance_x = 0.0f;
    bool rtl = false;
};

struct BitmapFontDesc {
    StrId font_id{};
    Str png_asset_path;
    u32 cell_width = 8;
    u32 cell_height = 16;
    u32 first_codepoint = 32;
};

struct GlyphBitmap {
    i32 left = 0;
    i32 top = 0;
    u32 width = 0;
    u32 height = 0;
    std::vector<u8> coverage;
};

class TextShaper {
public:
    TextShaper();
    ~TextShaper();

    TextShaper(const TextShaper&) = delete;
    TextShaper& operator=(const TextShaper&) = delete;

    [[nodiscard]] bool load_font_file(StrView ttf_path, u32 pixel_size = 24);
    [[nodiscard]] Opt<GlyphBitmap> rasterize_glyph(u32 glyph_id) const;
    [[nodiscard]] ShapedRun shape_utf8(StrView utf8_text, bool rtl = false) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// --- Debug HUD Panel Registry (Dear ImGui-compatible diagnostic seam) ---

struct DebugHudContext {
    std::vector<Str> lines;
    void text(StrView line) { lines.emplace_back(line); }
};

class DebugHudRegistry {
public:
    using PanelFn = std::function<void(DebugHudContext&)>;

    void register_panel(StrId id, Str title, PanelFn fn);
    bool unregister_panel(StrId id);
    void render_all(DebugHudContext& ctx) const;
    [[nodiscard]] usize panel_count() const noexcept { return panels_.size(); }

private:
    struct Panel {
        StrId id{};
        Str title;
        PanelFn fn;
    };
    std::vector<Panel> panels_;
};

// --- SDL3 Gamepad Input Seam ---

struct GamepadState {
    bool connected = false;
    Vec2 left_stick{0.0f, 0.0f};
    Vec2 right_stick{0.0f, 0.0f};
    u32 buttons_mask = 0;
};

[[nodiscard]] std::vector<GamepadState> poll_gamepads();

// --- Explicit Select-to-Edit UI Interaction Model ---

using UiEditMode = engine::core::MenuEditMode;
using UiOptionRow = engine::core::MenuOptionRow;
using UiCommitEvent = engine::core::MenuCommitEvent;
using UiSelectToEditController = engine::core::SelectToEditController;

} // namespace engine::client
