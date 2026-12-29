#include <engine/core/log/log.hpp>

#include "overlay_rml_internal.hpp"

#include <algorithm>
#include <utility>

#if defined(ENGINE_HAS_RMLUI)

namespace client::internal {

double RmlSystemBackend::GetElapsedTime() {
    return m_elapsed;
}

bool RmlSystemBackend::LogMessage(Rml::Log::Type type, const Rml::String& message) {
    if (type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT) {
        core::LogMessage(core::LogLevel::Error, "rmlui", message);
    } else if (type == Rml::Log::LT_WARNING) {
        core::LogMessage(core::LogLevel::Warn, "rmlui", message);
    }
    return true;
}

void RmlRenderBackend::BeginFrame(OverlayFrameOutput& out_frame) noexcept {
    m_frame = &out_frame;
    m_frame->ClearFrame();
    m_scissor = OverlayScissorRect{};
}

void RmlRenderBackend::EndFrame(core::i32 viewport_w, core::i32 viewport_h, core::u64 content_generation) {
    if (m_frame != nullptr) {
        m_frame->compiled_geometry_count = static_cast<core::u64>(m_geometries.size());
        m_frame->active_texture_count = static_cast<core::u64>(m_textures.size());
        m_frame->cached_viewport_width = viewport_w;
        m_frame->cached_viewport_height = viewport_h;
        m_frame->cached_content_generation = content_generation;
        CollectReferencedTextures(*m_frame);
        m_frame->valid = true;
    }
    m_frame = nullptr;
}

void RmlRenderBackend::Reset() {
    m_frame = nullptr;
    m_scissor = OverlayScissorRect{};
    m_next_geometry_id = 1u;
    m_next_texture_id = 1u;
    m_geometries.clear();
    m_textures.clear();
}

Rml::CompiledGeometryHandle RmlRenderBackend::CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                              Rml::Span<const int> indices) {
    StoredGeometry geom{};
    geom.vertices.reserve(vertices.size());
    for (const Rml::Vertex& v : vertices) {
        geom.vertices.push_back(OverlayVertex{
            .x = v.position.x,
            .y = v.position.y,
            .u = v.tex_coord.x,
            .v = v.tex_coord.y,
            .r = v.colour.red,
            .g = v.colour.green,
            .b = v.colour.blue,
            .a = v.colour.alpha,
        });
    }
    geom.indices.reserve(indices.size());
    for (const int idx : indices) {
        geom.indices.push_back(idx >= 0 ? static_cast<core::u32>(idx) : 0u);
    }
    const core::u64 id = m_next_geometry_id++;
    m_geometries.emplace(id, std::move(geom));
    return static_cast<Rml::CompiledGeometryHandle>(id);
}

void RmlRenderBackend::RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
                                      Rml::TextureHandle texture) {
    if (m_frame == nullptr) return;
    const auto it = m_geometries.find(static_cast<core::u64>(geometry));
    if (it == m_geometries.end()) return;

    const StoredGeometry& geom = it->second;
    OverlayDrawCommand cmd{};
    cmd.geometry_id = static_cast<core::u64>(geometry);
    cmd.texture_id = static_cast<core::u64>(texture);
    cmd.translate_x = translation.x;
    cmd.translate_y = translation.y;
    cmd.scissor = m_scissor;
    cmd.blend_state = rhi::BlendState::PremultipliedAlpha;
    cmd.vertex_offset = m_frame->vertices.size();
    cmd.vertex_count = geom.vertices.size();
    cmd.index_offset = m_frame->indices.size();
    cmd.index_count = geom.indices.size();

    m_frame->vertices.insert(m_frame->vertices.end(), geom.vertices.begin(), geom.vertices.end());
    m_frame->indices.insert(m_frame->indices.end(), geom.indices.begin(), geom.indices.end());
    m_frame->commands.push_back(cmd);
}

void RmlRenderBackend::ReleaseGeometry(Rml::CompiledGeometryHandle geometry) {
    m_geometries.erase(static_cast<core::u64>(geometry));
}

Rml::TextureHandle RmlRenderBackend::LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String&) {
    texture_dimensions = Rml::Vector2i{1, 1};
    StoredTexture tex{
        .width = 1,
        .height = 1,
        .revision = 1u,
        .rgba = {kWhiteChannel, kWhiteChannel, kWhiteChannel, kWhiteChannel},
    };
    const core::u64 id = m_next_texture_id++;
    m_textures.emplace(id, std::move(tex));
    return static_cast<Rml::TextureHandle>(id);
}

Rml::TextureHandle RmlRenderBackend::GenerateTexture(Rml::Span<const Rml::byte> source,
                                                     Rml::Vector2i source_dimensions) {
    StoredTexture tex{};
    tex.width = std::max(0, source_dimensions.x);
    tex.height = std::max(0, source_dimensions.y);
    tex.revision = m_next_texture_revision++;
    tex.rgba.assign(source.begin(), source.end());
    const core::u64 id = m_next_texture_id++;
    m_textures.emplace(id, std::move(tex));
    return static_cast<Rml::TextureHandle>(id);
}

void RmlRenderBackend::ReleaseTexture(Rml::TextureHandle texture) {
    m_textures.erase(static_cast<core::u64>(texture));
}

void RmlRenderBackend::EnableScissorRegion(bool enable) {
    m_scissor.enabled = enable;
}

void RmlRenderBackend::SetScissorRegion(Rml::Rectanglei region) {
    m_scissor.x = region.Left();
    m_scissor.y = region.Top();
    m_scissor.width = region.Width();
    m_scissor.height = region.Height();
}

void RmlRenderBackend::CollectReferencedTextures(OverlayFrameOutput& out_frame) const {
    ankerl::unordered_dense::set<core::u64> seen{};
    for (const OverlayDrawCommand& cmd : out_frame.commands) {
        if (cmd.texture_id == 0u || !seen.insert(cmd.texture_id).second) continue;
        const auto it = m_textures.find(cmd.texture_id);
        if (it == m_textures.end()) continue;
        out_frame.textures.push_back(OverlayTexture{
            .id = cmd.texture_id,
            .width = it->second.width,
            .height = it->second.height,
            .revision = it->second.revision,
            .rgba = it->second.rgba,
        });
    }
}

} // namespace client::internal

#endif
