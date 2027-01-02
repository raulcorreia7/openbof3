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

    Rml::TextureHandle LoadTexture(Rml::Vector2i& dimensions, const Rml::String& source) override;
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions) override;
    void ReleaseTexture(Rml::TextureHandle texture) override;

    void SetTransform(const Rml::Matrix4f* transform) override;
    void EnableScissorRegion(bool enable) override;
    void SetScissorRegion(Rml::Rectanglei region) override;

private:
    StoredTexture ResolveTexture(const Rml::String& source, core::ByteSpan raw, core::i32& scale);
    Rml::TextureHandle StoreTexture(StoredTexture texture);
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
    mutable std::vector<OverlayTexture> m_prev_textures{};
    mutable ankerl::unordered_dense::map<core::u64, OverlayTexture*> m_collect_slots{};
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
