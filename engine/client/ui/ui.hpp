#pragma once

// Scriptable Flexbox UI layout engine (4:3 to 32:9 responsive),
// 13-language HarfBuzz + FreeType2 complex shaping + MSDF/SDF glyph metrics + bitmap PNG font support,
// SDL_Gamepad input seam, and DebugHUDRegistry.

#include <engine/core/math.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/menu_edit.hpp>
#include <engine/core/strings.hpp>

#include <functional>
#include <memory>
#include <vector>

namespace client {

using core::f32;
using core::i32;
using core::Opt;
using core::Span;
using core::Str;
using core::StrID;
using core::StrView;
using core::u32;
using core::u8;
using core::usize;
using core::Vec2;
using core::Vec4;
using core::VirtualArena;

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

struct UIRect {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;
};

struct UIStyle {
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

struct UINode {
    StrID id{};
    UIStyle style{};
    UIRect computed{};
    std::vector<UINode> children;
};

// Computes Flexbox layout for the tree rooted at `root` within [0, viewport_w] x [0, viewport_h].
void ComputeFlexboxLayout(UINode& root, f32 viewport_w, f32 viewport_h);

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

inline constexpr u32 kDefaultBitmapFontCellWidthPx = 8u;
inline constexpr u32 kDefaultBitmapFontCellHeightPx = 16u;
inline constexpr u32 kDefaultBitmapFontFirstCodepoint = 32u;
inline constexpr u32 kDefaultFontPixelSizePx = 24u;
inline constexpr usize kDefaultArenaQuadCapacity = 4096u;
inline constexpr usize kInitialArenaQuadChunk = 256u;
inline constexpr usize kArenaQuadGrowthFactor = 2u;

struct BitmapFontDesc {
    StrID font_id{};
    Str png_asset_path;
    u32 cell_width = kDefaultBitmapFontCellWidthPx;
    u32 cell_height = kDefaultBitmapFontCellHeightPx;
    u32 first_codepoint = kDefaultBitmapFontFirstCodepoint;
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

    [[nodiscard]] bool LoadFontFile(StrView ttf_path, u32 pixel_size = kDefaultFontPixelSizePx);
    [[nodiscard]] bool AddFallbackFont(StrView ttf_path);
    [[nodiscard]] Opt<GlyphBitmap> RasterizeGlyph(u32 glyph_id, u32 font_index = 0) const;
    [[nodiscard]] ShapedRun ShapeUtf8(StrView utf8_text, bool rtl = false) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

// --- Debug HUD Panel Registry (Dear ImGui-compatible diagnostic seam) ---

struct DebugHUDContext {
    std::vector<Str> lines;
    void Text(StrView line) { lines.emplace_back(line); }
};

class DebugHUDRegistry {
public:
    using PanelFn = std::function<void(DebugHUDContext&)>;

    void RegisterPanel(StrID id, Str title, PanelFn fn);
    bool UnregisterPanel(StrID id);
    void RenderAll(DebugHUDContext& ctx) const;
    [[nodiscard]] usize PanelCount() const noexcept { return m_panels.size(); }

private:
    struct Panel {
        StrID id{};
        Str title;
        PanelFn fn;
    };
    std::vector<Panel> m_panels;
};

// --- SDL3 Gamepad Input Seam ---

struct GamepadState {
    bool connected = false;
    Vec2 left_stick{0.0f, 0.0f};
    Vec2 right_stick{0.0f, 0.0f};
    u32 buttons_mask = 0;
};

[[nodiscard]] std::vector<GamepadState> PollGamepads();

// --- Explicit Select-to-Edit UI Interaction Model ---

using UIEditMode = core::MenuEditMode;
using UIOptionRow = core::MenuOptionRow;
using UICommitEvent = core::MenuCommitEvent;
using UISelectToEditController = core::MenuEditSystem;

// --- Zero-Heap Per-Frame Arena UI Draw List ---

struct UIDrawQuad {
    UIRect rect{};
    Vec4 rgba{1.0f, 1.0f, 1.0f, 1.0f};
    u32 layer = 0u;
    u32 texture_slot = 0u;
    Vec2 uv_min{0.0f, 0.0f};
    Vec2 uv_max{1.0f, 1.0f};
};

struct UIDrawLabel {
    UIRect rect{};
    Vec4 rgba{1.0f, 1.0f, 1.0f, 1.0f};
    u32 layer = 0u;
    f32 font_scale = 1.0f;
    StrView text{};
};

class ArenaUIDrawList {
public:
    explicit ArenaUIDrawList(core::VirtualArena& arena, usize max_quads = kDefaultArenaQuadCapacity) noexcept
        : m_arena(&arena), m_max_quads(max_quads) {}

    void Reset() noexcept {
        m_data = nullptr;
        m_count = 0u;
        m_capacity = 0u;
        m_labels = nullptr;
        m_label_count = 0u;
        m_label_capacity = 0u;
    }

    bool PushQuad(const UIDrawQuad& quad) noexcept {
        if (m_count >= m_max_quads) return false;
        if (m_count == m_capacity) {
            const usize next_cap = m_capacity == 0u ? std::min<usize>(kInitialArenaQuadChunk, m_max_quads)
                                                    : std::min<usize>(m_capacity * kArenaQuadGrowthFactor, m_max_quads);
            auto* next_buf = m_arena->Alloc<UIDrawQuad>(next_cap);
            if (next_buf == nullptr) return false;
            if (m_count > 0u) std::memcpy(next_buf, m_data, m_count * sizeof(UIDrawQuad));
            m_data = next_buf;
            m_capacity = next_cap;
        }
        m_data[m_count++] = quad;
        return true;
    }

    [[nodiscard]] StrView CopyText(StrView text) noexcept {
        if (text.empty() || m_arena == nullptr) return {};
        auto* dst = m_arena->Alloc<char>(text.size());
        if (dst == nullptr) return {};
        std::memcpy(dst, text.data(), text.size());
        return StrView{dst, text.size()};
    }

    bool PushLabel(const UIDrawLabel& label) noexcept {
        if (m_label_count >= m_max_quads) return false;
        if (m_label_count == m_label_capacity) {
            const usize next_cap = m_label_capacity == 0u
                                       ? std::min<usize>(kInitialArenaQuadChunk, m_max_quads)
                                       : std::min<usize>(m_label_capacity * kArenaQuadGrowthFactor, m_max_quads);
            auto* next_buf = m_arena->Alloc<UIDrawLabel>(next_cap);
            if (next_buf == nullptr) return false;
            if (m_label_count > 0u) std::memcpy(next_buf, m_labels, m_label_count * sizeof(UIDrawLabel));
            m_labels = next_buf;
            m_label_capacity = next_cap;
        }
        m_labels[m_label_count++] = label;
        return true;
    }

    [[nodiscard]] Span<const UIDrawQuad> Quads() const noexcept { return Span<const UIDrawQuad>{m_data, m_count}; }
    [[nodiscard]] Span<const UIDrawLabel> Labels() const noexcept {
        return Span<const UIDrawLabel>{m_labels, m_label_count};
    }
    [[nodiscard]] usize Count() const noexcept { return m_count; }
    [[nodiscard]] usize LabelCount() const noexcept { return m_label_count; }
    [[nodiscard]] bool empty() const noexcept { return m_count == 0u && m_label_count == 0u; }

private:
    core::VirtualArena* m_arena = nullptr;
    UIDrawQuad* m_data = nullptr;
    UIDrawLabel* m_labels = nullptr;
    usize m_count = 0u;
    usize m_capacity = 0u;
    usize m_label_count = 0u;
    usize m_label_capacity = 0u;
    usize m_max_quads = kDefaultArenaQuadCapacity;
};

} // namespace client
