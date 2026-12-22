#pragma once

// Scriptable Flexbox UI layout engine (4:3 to 32:9 responsive),
// 13-language HarfBuzz + FreeType2 complex shaping + MSDF/SDF glyph metrics + bitmap PNG font support,
// SDL_Gamepad input seam, and DebugHudRegistry.

#include <engine/core/arena.hpp>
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
    u32 font_index = 0;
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
    [[nodiscard]] bool add_fallback_font(StrView ttf_path);
    [[nodiscard]] Opt<GlyphBitmap> rasterize_glyph(u32 glyph_id, u32 font_index = 0) const;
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

// --- Zero-Heap Per-Frame Arena UI Draw List ---

struct UiDrawQuad {
    UiRect rect{};
    Vec4 rgba{1.0f, 1.0f, 1.0f, 1.0f};
    u32 layer = 0u;
    u32 texture_slot = 0u;
    Vec2 uv_min{0.0f, 0.0f};
    Vec2 uv_max{1.0f, 1.0f};
};

class ArenaUiDrawList {
public:
    explicit ArenaUiDrawList(engine::core::VirtualArena& arena, usize max_quads = 4096u) noexcept
        : arena_(&arena), max_quads_(max_quads) {}

    void reset() noexcept {
        data_ = nullptr;
        count_ = 0u;
        capacity_ = 0u;
    }

    bool push_quad(const UiDrawQuad& quad) noexcept {
        if (count_ >= max_quads_) return false;
        if (count_ == capacity_) {
            const usize next_cap =
                capacity_ == 0u ? std::min<usize>(256u, max_quads_) : std::min<usize>(capacity_ * 2u, max_quads_);
            auto* next_buf = arena_->alloc<UiDrawQuad>(next_cap);
            if (next_buf == nullptr) return false;
            if (count_ > 0u) std::memcpy(next_buf, data_, count_ * sizeof(UiDrawQuad));
            data_ = next_buf;
            capacity_ = next_cap;
        }
        data_[count_++] = quad;
        return true;
    }

    [[nodiscard]] Span<const UiDrawQuad> quads() const noexcept { return Span<const UiDrawQuad>{data_, count_}; }
    [[nodiscard]] usize count() const noexcept { return count_; }
    [[nodiscard]] bool empty() const noexcept { return count_ == 0u; }

private:
    engine::core::VirtualArena* arena_ = nullptr;
    UiDrawQuad* data_ = nullptr;
    usize count_ = 0u;
    usize capacity_ = 0u;
    usize max_quads_ = 4096u;
};

} // namespace engine::client
