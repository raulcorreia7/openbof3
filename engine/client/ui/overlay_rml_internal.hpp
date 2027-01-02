#pragma once

// Internal declarations shared across the RmlUi overlay host translation units.

#include <engine/client/ui/overlay_host.hpp>
#include <engine/client/ui/ui.hpp>
#include <engine/core/i18n/text_metrics.hpp>

#include <ankerl/unordered_dense.h>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#ifdef ENGINE_HAS_RMLUI
  #include <RmlUi/Core.h>
#endif

namespace client::internal {

inline constexpr core::u8 kWhiteChannel = 255u;
inline constexpr core::f32 kInvByte = 1.0f / 255.0f;
inline constexpr core::usize kRgbaStride = 4u;
inline constexpr core::usize kRgbaAlphaOffset = 3u;
inline constexpr core::i32 kDefaultFontSizePx = 16;
inline constexpr core::i32 kMinFontSizePx = 6;
inline constexpr core::i32 kMaxFontSizePx = 256;
inline constexpr core::u16 kFontWeightRegular = 400u;
inline constexpr core::u16 kFontWeightBold = 700u;
inline constexpr core::u8 kFontStyleNormal = 0u;
inline constexpr core::f32 kFontAscentRatio = 0.80f;
inline constexpr core::f32 kFontDescentRatio = 0.20f;
inline constexpr core::f32 kFontLineSpacingRatio = 1.25f;
inline constexpr core::f32 kFontXHeightRatio = 0.50f;
inline constexpr core::i32 kInitialAtlasSize = 256;
inline constexpr core::i32 kAtlasGlyphPad = 1;

#ifdef ENGINE_HAS_RMLUI
// Control attributes and change payloads are scalars. Rml's generic vector
// formatter indexes across distinct members of its vector and colour structs.
[[nodiscard]] inline Rml::String ScalarText(const Rml::Variant* value, Rml::String fallback = {}) {
    if (!value) return fallback;
    switch (value->GetType()) {
    case Rml::Variant::VECTOR2:
    case Rml::Variant::VECTOR3:
    case Rml::Variant::VECTOR4:
    case Rml::Variant::COLOURF:
    case Rml::Variant::COLOURB:
        return fallback;
    default:
        return value->Get<Rml::String>(std::move(fallback));
    }
}

struct StoredGeometry {
    Rml::Vector2f uv_scale{1.0f, 1.0f};
    std::vector<OverlayVertex> vertices{};
    std::vector<core::u32> indices{};
};

struct StoredTexture {
    rhi::BlendState blend = rhi::BlendState::PremultipliedAlpha;
    core::i32 width = 0;
    core::i32 height = 0;
    core::u64 revision = 1u;
    bool repeat = false;
    bool pixel_art = false;
    std::vector<core::u8> rgba{};
};

[[nodiscard]] core::Opt<core::Str> ResolveGameUiChromeFilename(core::StrView raw);

struct GlyphKey {
    core::u32 face_id = 0u;
    core::i32 size_px = kDefaultFontSizePx;
    core::u32 font_index = 0u;
    core::u32 glyph_id = 0u;
    bool fallback = false;

    [[nodiscard]] constexpr bool operator==(const GlyphKey&) const noexcept = default;
};

struct GlyphKeyHash {
    [[nodiscard]] core::usize operator()(const GlyphKey& k) const noexcept {
        constexpr core::u64 kGlyphHashMul = 0x9e3779b97f4a7c15ULL;
        constexpr core::u64 kGlyphFaceMul = 0xbf58476d1ce4e5b9ULL;
        constexpr core::u64 kGlyphFallbackMix = 0x517cc1b727220a95ULL;
        constexpr core::u32 kGlyphFontIndexShift = 32u;
        const core::u64 h0 = static_cast<core::u64>(k.face_id) * kGlyphFaceMul;
        const core::u64 h1 = static_cast<core::u64>(static_cast<core::u32>(k.size_px)) * kGlyphHashMul;
        const core::u64 h2 =
            (static_cast<core::u64>(k.font_index) << kGlyphFontIndexShift) | static_cast<core::u64>(k.glyph_id);
        return static_cast<core::usize>(h0 ^ h1 ^ h2 ^ (k.fallback ? kGlyphFallbackMix : 0u));
    }
};

struct FaceKey {
    core::u64 family_hash = 0u;
    core::u8 style = kFontStyleNormal;
    core::u16 weight = kFontWeightRegular;
    core::i32 size_px = kDefaultFontSizePx;

    [[nodiscard]] constexpr bool operator==(const FaceKey&) const noexcept = default;
};

struct FaceKeyHash {
    [[nodiscard]] core::usize operator()(const FaceKey& k) const noexcept {
        constexpr core::u64 kFaceMixA = 0x9e3779b97f4a7c15ULL;
        constexpr core::u64 kFaceMixB = 0xbf58476d1ce4e5b9ULL;
        constexpr core::u32 kStyleShift = 48u;
        constexpr core::u32 kWeightShift = 32u;
        const core::u64 packed = (static_cast<core::u64>(k.style) << kStyleShift) |
                                 (static_cast<core::u64>(k.weight) << kWeightShift) |
                                 static_cast<core::u64>(static_cast<core::u32>(k.size_px));
        return static_cast<core::usize>((k.family_hash * kFaceMixA) ^ (packed * kFaceMixB));
    }
};

struct PackedGlyph {
    core::i32 x = 0;
    core::i32 y = 0;
    core::u32 width = 0u;
    core::u32 height = 0u;
    core::i32 bearing_x = 0;
    core::i32 bearing_y = 0;
};

class RmlGlyphAtlas {
public:
    RmlGlyphAtlas();

    void Reset();
    void InvalidateEntries();
    void ReleaseAllTextures() noexcept;
    void PurgeRetiredTextures(Rml::RenderManager& render_manager) noexcept;

    [[nodiscard]] int Version() const noexcept { return m_version; }
    [[nodiscard]] core::i32 Width() const noexcept { return m_width; }
    [[nodiscard]] core::i32 Height() const noexcept { return m_height; }

    [[nodiscard]] const PackedGlyph* Find(const GlyphKey& key) const noexcept;
    [[nodiscard]] const PackedGlyph* Insert(const GlyphKey& key, const GlyphBitmap& bitmap);
    [[nodiscard]] Rml::Texture ResolveTexture(Rml::RenderManager& render_manager);

private:
    struct RenderManagerSlot {
        Rml::CallbackTexture current{};
        std::vector<Rml::CallbackTexture> retired{};
        int version = 0;
        bool materialized = false;
    };

    bool GrowAtlas();
    bool ReserveShelfSlot(core::i32 gw, core::i32 gh);
    void BlitPremultipliedCoverage(core::i32 dst_x, core::i32 dst_y, core::i32 gw, core::i32 gh,
                                   const std::vector<core::u8>& coverage) noexcept;

    core::i32 m_width = kInitialAtlasSize;
    core::i32 m_height = kInitialAtlasSize;
    core::i32 m_cursor_x = kAtlasGlyphPad;
    core::i32 m_cursor_y = kAtlasGlyphPad;
    core::i32 m_shelf_height = 0;
    int m_version = 1;
    std::vector<core::u8> m_rgba{};
    ankerl::unordered_dense::map<GlyphKey, PackedGlyph, GlyphKeyHash> m_glyphs{};
    ankerl::unordered_dense::map<Rml::RenderManager*, RenderManagerSlot> m_render_textures{};
};

class RmlSystemBackend final : public Rml::SystemInterface {
public:
    void SetElapsed(core::f64 elapsed) noexcept { m_elapsed = elapsed; }
    void Reset() noexcept { m_elapsed = 0.0; }

    double GetElapsedTime() override;
    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override;

private:
    core::f64 m_elapsed = 0.0;
};

class RmlRenderBackend final : public Rml::RenderInterface {
public:
    void SetFallbackResolver(OverlayTextureFallback fallback) noexcept { m_fallback = fallback; }
    void BeginFrame(OverlayFrameOutput& out_frame) noexcept;
    void EndFrame(core::i32 viewport_w, core::i32 viewport_h, core::u64 content_generation);
    void Reset();

    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                Rml::Span<const int> indices) override;
    void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
                        Rml::TextureHandle texture) override;
    void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;

    Rml::TextureHandle LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String&) override;
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions) override;
    void ReleaseTexture(Rml::TextureHandle texture) override;

    void SetTransform(const Rml::Matrix4f* transform) override;
    void EnableScissorRegion(bool enable) override;
    void SetScissorRegion(Rml::Rectanglei region) override;

private:
    void CollectReferencedTextures(OverlayFrameOutput& out_frame) const;

    OverlayFrameOutput* m_frame = nullptr;
    OverlayTextureFallback m_fallback{};
    OverlayScissorRect m_scissor{};
    core::Opt<Rml::Matrix4f> m_transform{};
    core::u64 m_next_geometry_id = 1u;
    core::u64 m_next_texture_id = 1u;
    core::u64 m_next_texture_revision = 1u;
    ankerl::unordered_dense::map<core::u64, StoredGeometry> m_geometries{};
    ankerl::unordered_dense::map<core::u64, StoredTexture> m_textures{};
};

class RmlFontBackend final : public Rml::FontEngineInterface {
public:
    struct FontSource {
        core::Str path{};
        core::Str normalized_family{};
        core::u8 style = kFontStyleNormal;
        core::u16 weight = kFontWeightRegular;
        std::vector<core::byte> bytes{};
    };

    struct FaceRecord {
        core::u32 face_id = 0u;
        core::Str normalized_family{};
        core::u8 style = kFontStyleNormal;
        core::u16 weight = kFontWeightRegular;
        core::i32 size_px = kDefaultFontSizePx;
        Rml::FontMetrics metrics{};
        std::unique_ptr<TextShaper> shaper{};
        bool loaded_font = false;
    };

    void SetFileLoader(OverlayFileLoader loader) noexcept { m_file_loader = loader; }

    bool RegisterFontFace(core::StrView file_name, core::StrView family, Rml::Style::FontStyle style,
                          Rml::Style::FontWeight weight, bool fallback_face = false);

    bool LoadFontFace(const Rml::String& file_name, int, bool fallback_face, Rml::Style::FontWeight weight) override;
    Rml::FontFaceHandle GetFontFaceHandle(const Rml::String& family, Rml::Style::FontStyle style,
                                          Rml::Style::FontWeight weight, int size) override;
    const Rml::FontMetrics& GetFontMetrics(Rml::FontFaceHandle handle) override;
    int GetStringWidth(Rml::FontFaceHandle handle, Rml::StringView string, const Rml::TextShapingContext&,
                       Rml::Character) override;
    int GenerateString(Rml::RenderManager& render_manager, Rml::FontFaceHandle face_handle, Rml::FontEffectsHandle,
                       Rml::StringView string, Rml::Vector2f position, Rml::ColourbPremultiplied colour, float,
                       const Rml::TextShapingContext&, Rml::TexturedMeshList& mesh_list) override;
    int GetVersion(Rml::FontFaceHandle) override;
    void ReleaseFontResources() override;

    void PurgeRetiredTextures(Rml::RenderManager& render_manager) noexcept;
    void Reset();
    [[nodiscard]] core::i32 MeasureUtf8(core::StrView text, core::i32 size_px);
    [[nodiscard]] core::u32 FontRevision() const noexcept { return m_font_revision; }
    [[nodiscard]] core::u32 FaceGlyphId(Rml::FontFaceHandle handle) const noexcept;
    [[nodiscard]] const core::i18n::FontFaceStack& FontStack() const noexcept { return m_font_stack; }

private:
    [[nodiscard]] const FontSource* ResolveFontSource(core::StrView normalized_family, core::u8 style,
                                                      core::u16 weight) const noexcept;
    void ConfigureFaceShaper(FaceRecord& rec);
    static void AppendGlyphQuad(Rml::Mesh& mesh, const PackedGlyph& glyph, core::f32 x0, core::f32 y0,
                                Rml::ColourbPremultiplied colour);
    [[nodiscard]] core::i32 EmitShapedGlyphQuads(FaceRecord& face, core::StrView text, Rml::Vector2f position,
                                                 Rml::ColourbPremultiplied colour, Rml::Mesh& mesh);
    [[nodiscard]] core::i32 EmitFallbackGlyphQuads(core::u32 face_id, core::i32 size_px, core::StrView text,
                                                   Rml::Vector2f position, Rml::ColourbPremultiplied colour,
                                                   Rml::Mesh& mesh);

    OverlayFileLoader m_file_loader{};
    std::vector<FontSource> m_registered_fonts{};
    std::vector<FontSource> m_fallback_fonts{};
    core::i18n::FontFaceStack m_font_stack{};
    core::u64 m_next_face_handle = 1u;
    core::u32 m_next_glyph_face_id = 1u;
    core::u32 m_font_revision = 1u;
    ankerl::unordered_dense::map<Rml::FontFaceHandle, FaceRecord> m_faces{};
    ankerl::unordered_dense::map<FaceKey, Rml::FontFaceHandle, FaceKeyHash> m_face_lookup{};
    RmlGlyphAtlas m_atlas{};
    Rml::FontMetrics m_default_metrics{
        .size = kDefaultFontSizePx,
        .ascent = static_cast<core::f32>(kDefaultFontSizePx) * kFontAscentRatio,
        .descent = static_cast<core::f32>(kDefaultFontSizePx) * kFontDescentRatio,
        .line_spacing = static_cast<core::f32>(kDefaultFontSizePx) * kFontLineSpacingRatio,
        .x_height = static_cast<core::f32>(kDefaultFontSizePx) * kFontXHeightRatio,
        .underline_position = 2.0f,
        .underline_thickness = 1.0f,
        .has_ellipsis = false,
    };
};

class RmlFileBackend final : public Rml::FileInterface {
public:
    void SetLoader(OverlayFileLoader loader) noexcept { m_loader = loader; }
    void Reset();

    Rml::FileHandle Open(const Rml::String& path) override;
    void Close(Rml::FileHandle file) override;
    core::usize Read(void* buffer, core::usize size, Rml::FileHandle file) override;
    bool Seek(Rml::FileHandle file, long offset, int origin) override;
    core::usize Tell(Rml::FileHandle file) override;
    core::usize Length(Rml::FileHandle file) override;

private:
    struct OpenFile {
        core::Str bytes{};
        core::usize cursor = 0u;
    };

    [[nodiscard]] static core::Str NormalizePath(core::StrView raw);

    OverlayFileLoader m_loader{};
    core::u64 m_next_handle = 1u;
    ankerl::unordered_dense::map<Rml::FileHandle, OpenFile> m_open_files{};
};

// Custom RmlUi 6.3 widget instancers (<ui-progress>, <ui-glyph>, <ui-focus-scope>)
// and built-in DataModel pipe transforms (percent, comma, clock, upper, lower, glyph).
class RmlCustomWidgets {
public:
    RmlCustomWidgets();
    ~RmlCustomWidgets();
    RmlCustomWidgets(const RmlCustomWidgets&) = delete;
    RmlCustomWidgets& operator=(const RmlCustomWidgets&) = delete;

    void RegisterAll();

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

void SetActiveInputGlyphFamily(core::u8 family) noexcept;
[[nodiscard]] core::u8 ActiveInputGlyphFamily() noexcept;
void RefreshGlyphElements(Rml::Context& context);
void RegisterRmlDataTransforms(Rml::DataModelConstructor& model);

#endif

} // namespace client::internal
