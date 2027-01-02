#pragma once

// Backend-agnostic overlay document host interface emitting renderer-agnostic
// alpha-blended draw batches with glyph atlas textures, UVs, scissor
// rects, refcounted runtime lifetime, and >60 Hz frame caching.

#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/rhi/types.hpp>

#include <memory>
#include <vector>

namespace sim {
struct RenderFrameOutput;
} // namespace sim

namespace client::ui {
struct ViewModelValue;
class ScreenRegistry;
class ComponentRegistry;
} // namespace client::ui

namespace client {

inline constexpr core::u32 kDefaultOverlayLayer = 900u;

enum class UiScreenBit : core::u32 {
    FieldHud = 1u << 0u,
    BattleHud = 1u << 1u,
    CampMenu = 1u << 2u,
    Dialogue = 1u << 3u,
    Shop = 1u << 4u,
    Title = 1u << 5u,
    Settings = 1u << 6u,
    WorldMap = 1u << 7u,
    Fishing = 1u << 8u,
    FairyVillage = 1u << 9u,
    SaveBrowser = 1u << 10u,
    ModWidgets = 1u << 11u,
};

struct OverlayInputEvent {
    enum class Kind : core::u8 {
        Move,
        Press,
        Release,
        Scroll,
        Text,
        Up,
        Down,
        Left,
        Right,
        Next,
        Previous,
        Confirm,
        Cancel
    };
    Kind kind = Kind::Move;
    // Pointer coordinates are physical drawable pixels.
    core::i32 x = 0;
    core::i32 y = 0;
    core::f32 wheel = 0.0f;
    core::StrView text{};
};

[[nodiscard]] core::u32 OverlayScreenMask(core::StrView screen_id) noexcept;

struct OverlayAction {
    enum class Kind : core::u8 { Click, ValueChanged };
    core::Str screen_id{};
    core::Str action_id{};
    core::Str value{};
    Kind kind = Kind::Click;
    core::Str owner_pack{};
    core::u64 generation = 0u;
};

struct OverlayVertex {
    core::f32 x = 0.0f;
    core::f32 y = 0.0f;
    core::f32 u = 0.0f;
    core::f32 v = 0.0f;
    core::u8 r = 255u;
    core::u8 g = 255u;
    core::u8 b = 255u;
    core::u8 a = 255u;
};

struct OverlayScissorRect {
    core::i32 x = 0;
    core::i32 y = 0;
    core::i32 width = 0;
    core::i32 height = 0;
    bool enabled = false;
};

struct OverlayTexture {
    core::u64 id = 0u;
    core::i32 width = 0;
    core::i32 height = 0;
    core::u64 revision = 0u;
    bool repeat = false;
    bool pixel_art = false;
    std::vector<core::u8> rgba{}; // RGBA8 texels in the draw command's alpha convention.
};

struct OverlayDrawCommand {
    core::u64 geometry_id = 0u;
    core::u64 texture_id = 0u;
    core::f32 translate_x = 0.0f;
    core::f32 translate_y = 0.0f;
    OverlayScissorRect scissor{};
    rhi::BlendState blend_state = rhi::BlendState::PremultipliedAlpha;
    core::usize vertex_offset = 0u;
    core::usize vertex_count = 0u;
    core::usize index_offset = 0u;
    core::usize index_count = 0u;
    core::f32 opacity = 1.0f;
    core::f32 u_scale = 1.0f;
    core::f32 v_scale = 1.0f;
};

struct OverlayFrameOutput {
    std::vector<OverlayVertex> vertices{};
    std::vector<core::u32> indices{};
    std::vector<OverlayDrawCommand> commands{};
    std::vector<OverlayTexture> textures{};
    core::u64 compiled_geometry_count = 0u;
    core::u64 active_texture_count = 0u;
    core::i32 cached_viewport_width = 0;
    core::i32 cached_viewport_height = 0;
    core::u64 cached_content_generation = 0u;
    bool cached_has_focus = true;
    bool valid = false;

    void ClearFrame() noexcept {
        vertices.clear();
        indices.clear();
        commands.clear();
        textures.clear();
        valid = false;
    }

    void InvalidateCache() noexcept { valid = false; }

    [[nodiscard]] bool IsCacheValidFor(core::i32 viewport_width, core::i32 viewport_height, bool has_focus,
                                       core::u64 content_generation) const noexcept {
        return valid && cached_viewport_width == viewport_width && cached_viewport_height == viewport_height &&
               cached_has_focus == has_focus && cached_content_generation == content_generation;
    }

    [[nodiscard]] const OverlayTexture* FindTexture(core::u64 texture_id) const noexcept {
        for (const OverlayTexture& tex : textures) {
            if (tex.id == texture_id) return &tex;
        }
        return nullptr;
    }
};

struct UiFonts;

struct OverlayFileLoader {
    void* ctx = nullptr;
    bool (*read)(void* ctx, core::StrView path, core::Str& out_bytes) = nullptr;
    const UiFonts* fonts = nullptr;
};

struct OverlayTextureFallback {
    void* ctx = nullptr;
    bool (*synthesize)(void* ctx, core::StrView source, OverlayTexture& out_tex) = nullptr;
};

class IOverlayHost {
public:
    virtual ~IOverlayHost() = default;

    virtual void SetFileLoader(OverlayFileLoader loader) noexcept = 0;

    [[nodiscard]] virtual bool Initialize(core::i32 viewport_width, core::i32 viewport_height,
                                          core::StrView context_name = "main") = 0;
    virtual void Shutdown() noexcept = 0;
    [[nodiscard]] virtual bool IsInitialized() const noexcept = 0;
    [[nodiscard]] virtual bool HasActiveDocument() const noexcept { return false; }

    virtual void Resize(core::i32 viewport_width, core::i32 viewport_height) = 0;
    virtual void SetDpRatio(core::f32 /*dp_ratio*/) {}
    virtual void SyncBinding(core::StrView key, core::StrView value) = 0;
    virtual void SyncTypedBinding(core::StrView key, const ui::ViewModelValue& value);
    virtual void SetScreenRegistry(const ui::ScreenRegistry* /*registry*/) noexcept {}
    virtual void SetComponentRegistry(const ui::ComponentRegistry* /*components*/) noexcept {}
    virtual void SetTextureFallback(OverlayTextureFallback /*fallback*/) noexcept {}
    virtual void SetBodyClass(core::StrView /*class_name*/, bool /*enabled*/) {}
    virtual void SetInputGlyphFamily(core::u8 /*glyph_family*/) noexcept {}
    virtual bool SetFocus(core::StrView /*screen_id*/, core::StrView /*element_id*/) { return false; }
    [[nodiscard]] virtual core::Str FocusedElementId(core::StrView /*screen_id*/) const { return {}; }
    [[nodiscard]] virtual bool HasDocumentLoaded(core::StrView /*screen_id*/) const noexcept { return false; }
    virtual void SetScreenVisible(core::StrView screen_id, bool visible) = 0;
    virtual void ForwardInput(const OverlayInputEvent& ev) = 0;
    [[nodiscard]] virtual std::vector<OverlayAction> DrainActions() = 0;
    [[nodiscard]] virtual core::u32 ReplacedScreensMask() const noexcept = 0;
    virtual void AdvanceClock(core::f64 dt_seconds) noexcept = 0;
    virtual void MarkContentDirty() noexcept = 0;
    [[nodiscard]] virtual core::u64 ContentGeneration() const noexcept = 0;

    [[nodiscard]] virtual bool LoadFontFace(core::StrView font_path, bool fallback_face = false) = 0;
    [[nodiscard]] virtual bool LoadDefaultSystemFonts(core::StrView primary_override = {}) = 0;
    [[nodiscard]] virtual bool LoadDocument(core::StrView document_path) = 0;
    [[nodiscard]] virtual bool LoadDocumentHidden(core::StrView document_path) { return LoadDocument(document_path); }
    [[nodiscard]] virtual bool LoadDocumentFromMemory(core::StrView document_markup) = 0;
    [[nodiscard]] virtual bool LoadDefaultDocument() = 0;
    virtual void HideAllDocuments() {}
    virtual void UnloadAllDocuments() = 0;

    [[nodiscard]] virtual core::i32 MeasureTextWidth(core::StrView text, core::i32 font_size_px = 16) const = 0;

    virtual void UpdateAndRender(OverlayFrameOutput& out_frame) = 0;
};

class OverlayHost final : public IOverlayHost {
public:
    OverlayHost();
    ~OverlayHost() override;

    OverlayHost(const OverlayHost&) = delete;
    OverlayHost& operator=(const OverlayHost&) = delete;

    [[nodiscard]] static bool IsAvailable() noexcept;
    [[nodiscard]] static core::u64 ActiveHostCount() noexcept;

    void SetFileLoader(OverlayFileLoader loader) noexcept override;

    [[nodiscard]] bool Initialize(core::i32 viewport_width, core::i32 viewport_height,
                                  core::StrView context_name = "main") override;
    void Shutdown() noexcept override;
    [[nodiscard]] bool IsInitialized() const noexcept override;
    [[nodiscard]] bool HasActiveDocument() const noexcept override;

    void Resize(core::i32 viewport_width, core::i32 viewport_height) override;
    void SetDpRatio(core::f32 dp_ratio) override;
    void SyncBinding(core::StrView key, core::StrView value) override;
    void SyncTypedBinding(core::StrView key, const ui::ViewModelValue& value) override;
    void SetScreenRegistry(const ui::ScreenRegistry* registry) noexcept override;
    void SetComponentRegistry(const ui::ComponentRegistry* components) noexcept override;
    void SetTextureFallback(OverlayTextureFallback fallback) noexcept override;
    void SetBodyClass(core::StrView class_name, bool enabled) override;
    void SetInputGlyphFamily(core::u8 glyph_family) noexcept override;
    bool SetFocus(core::StrView screen_id, core::StrView element_id) override;
    [[nodiscard]] core::Str FocusedElementId(core::StrView screen_id) const override;
    [[nodiscard]] bool HasDocumentLoaded(core::StrView screen_id) const noexcept override;
    void SetScreenVisible(core::StrView screen_id, bool visible) override;
    void ForwardInput(const OverlayInputEvent& ev) override;
    [[nodiscard]] std::vector<OverlayAction> DrainActions() override;
    [[nodiscard]] core::u32 ReplacedScreensMask() const noexcept override;
    void AdvanceClock(core::f64 dt_seconds) noexcept override;
    void MarkContentDirty() noexcept override;
    [[nodiscard]] core::u64 ContentGeneration() const noexcept override;

    [[nodiscard]] bool LoadFontFace(core::StrView font_path, bool fallback_face = false) override;
    [[nodiscard]] bool LoadDefaultSystemFonts(core::StrView primary_override = {}) override;
    [[nodiscard]] bool LoadDocument(core::StrView document_path) override;
    [[nodiscard]] bool LoadDocumentHidden(core::StrView document_path) override;
    [[nodiscard]] bool LoadDocumentFromMemory(core::StrView document_markup) override;
    [[nodiscard]] bool LoadDefaultDocument() override;
    void HideAllDocuments() override;
    void UnloadAllDocuments() override;

    [[nodiscard]] core::i32 MeasureTextWidth(core::StrView text, core::i32 font_size_px = 16) const override;

    void UpdateAndRender(OverlayFrameOutput& out_frame) override;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

[[nodiscard]] std::unique_ptr<IOverlayHost> CreateOverlayHost();

// Single-authority UI invariants: never render duplicate HUDs or decorative overlays on top of an
// already-rendering game UI. Either native game UI OR game-wired overlay UI renders for a screen,
// never both, with strict zero-pixel bypass when inactive or in Classic/Vanilla mode.
[[nodiscard]] constexpr bool ShouldRenderOverlayHost(bool initialized, bool has_active_doc, bool playing_movie,
                                                     bool vanilla) noexcept {
    return initialized && has_active_doc && !playing_movie && !vanilla;
}

[[nodiscard]] constexpr bool ShouldRenderNativeUiScreen(core::u32 replaced_screens_mask, core::u32 screen_bit,
                                                        bool vanilla) noexcept {
    return vanilla || ((replaced_screens_mask & screen_bit) == 0u);
}

// Converts OverlayFrameOutput indexed triangles into normalized [0, 1] sim::RenderTriangle entries
// with glyph/image textures, texel UVs, vertex colors, and scissor clipping. When borrow_textures is
// true, immutable overlay_frame texture pixels are borrowed zero-copy for the duration of out_frame.
void EmitOverlayFrameQuads(const OverlayFrameOutput& overlay_frame, core::i32 viewport_width, core::i32 viewport_height,
                           core::u32 layer, sim::RenderFrameOutput& out_frame, bool borrow_textures = false);

// Re-emits a cached OverlayFrameOutput on interpolated >60 Hz frames, invalidating and re-rendering
// cleanly when viewport size, window focus, or content generation changes. Returns true on cache hit.
bool EmitOverlayFrame(IOverlayHost& host, OverlayFrameOutput& cache, core::i32 viewport_width,
                      core::i32 viewport_height, bool has_focus, core::u32 layer, sim::RenderFrameOutput& out_frame);

// Synchronous presentation borrows the cache's immutable pixels through Draw. Keep the
// cache alive and unchanged until the scoped images and triangles leave the scene.
class ScopedOverlayDraw {
public:
    explicit ScopedOverlayDraw(sim::RenderFrameOutput& scene) noexcept : m_scene(scene) {}
    ~ScopedOverlayDraw();
    ScopedOverlayDraw(const ScopedOverlayDraw&) = delete;
    ScopedOverlayDraw& operator=(const ScopedOverlayDraw&) = delete;

    void Emit(IOverlayHost& host, OverlayFrameOutput& cache, core::UVec2 viewport, bool has_focus, core::u32 layer);

private:
    void RestoreScene() noexcept;
    sim::RenderFrameOutput& m_scene;
    core::usize m_image_count{};
    core::usize m_triangle_count{};
    bool m_active{};
};

} // namespace client
