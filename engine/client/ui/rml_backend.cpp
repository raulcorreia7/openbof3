#include <engine/client/ui/rml_backend.hpp>
#include <engine/client/ui/ui.hpp>
#include <engine/core/log/log.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cmath>

#if defined(ENGINE_HAS_RMLUI)
  #include <RmlUi/Core.h>
#endif

namespace client {

#if defined(ENGINE_HAS_RMLUI)

namespace {

constexpr core::u8 kWhiteChannel = 255u;
constexpr core::u32 kDefaultFontSizePx = 16u;
constexpr core::i32 kMinFontSizePx = 6;
constexpr core::i32 kMaxFontSizePx = 256;
constexpr float kFontAscentRatio = 0.80f;
constexpr float kFontDescentRatio = 0.20f;
constexpr float kFontLineSpacingRatio = 1.25f;
constexpr float kFontUnderlinePosRatio = 0.12f;
constexpr float kFontUnderlineThicknessRatio = 0.06f;
constexpr int kQuadBottomLeftIndex = 3;

struct StoredGeometry {
    std::vector<RmlVertex> vertices{};
    std::vector<core::u32> indices{};
};

struct StoredTexture {
    core::i32 width = 0;
    core::i32 height = 0;
    std::vector<core::u8> rgba{};
};

class RmlSystemBackend final : public Rml::SystemInterface {
public:
    void Advance(core::f64 dt_seconds) noexcept {
        if (dt_seconds > 0.0) m_elapsed += dt_seconds;
    }

    double GetElapsedTime() override { return m_elapsed; }

    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
        if (type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT) {
            core::LogMessage(core::LogLevel::Error, "rmlui", message);
        } else if (type == Rml::Log::LT_WARNING) {
            core::LogMessage(core::LogLevel::Warn, "rmlui", message);
        }
        return true;
    }

private:
    core::f64 m_elapsed = 0.0;
};

class RmlRenderBackend final : public Rml::RenderInterface {
public:
    void BeginFrame(RmlFrameOutput& out_frame) noexcept {
        m_frame = &out_frame;
        m_frame->ClearFrame();
        m_scissor = RmlScissorRect{};
    }

    void EndFrame() noexcept {
        if (m_frame != nullptr) {
            m_frame->compiled_geometry_count = static_cast<core::u64>(m_geometries.size());
            m_frame->active_texture_count = static_cast<core::u64>(m_textures.size());
        }
        m_frame = nullptr;
    }

    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                Rml::Span<const int> indices) override {
        StoredGeometry geom{};
        geom.vertices.reserve(vertices.size());
        for (const Rml::Vertex& v : vertices) {
            geom.vertices.push_back(RmlVertex{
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

    void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
                        Rml::TextureHandle texture) override {
        if (m_frame == nullptr) return;
        const auto it = m_geometries.find(static_cast<core::u64>(geometry));
        if (it == m_geometries.end()) return;

        const StoredGeometry& geom = it->second;
        RmlDrawCommand cmd{};
        cmd.geometry_id = static_cast<core::u64>(geometry);
        cmd.texture_id = static_cast<core::u64>(texture);
        cmd.translate_x = translation.x;
        cmd.translate_y = translation.y;
        cmd.scissor = m_scissor;
        cmd.vertex_offset = m_frame->vertices.size();
        cmd.vertex_count = geom.vertices.size();
        cmd.index_offset = m_frame->indices.size();
        cmd.index_count = geom.indices.size();

        m_frame->vertices.insert(m_frame->vertices.end(), geom.vertices.begin(), geom.vertices.end());
        m_frame->indices.insert(m_frame->indices.end(), geom.indices.begin(), geom.indices.end());
        m_frame->commands.push_back(cmd);
    }

    void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override {
        m_geometries.erase(static_cast<core::u64>(geometry));
    }

    Rml::TextureHandle LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String&) override {
        texture_dimensions = Rml::Vector2i{1, 1};
        StoredTexture tex{
            .width = 1, .height = 1, .rgba = {kWhiteChannel, kWhiteChannel, kWhiteChannel, kWhiteChannel}};
        const core::u64 id = m_next_texture_id++;
        m_textures.emplace(id, std::move(tex));
        return static_cast<Rml::TextureHandle>(id);
    }

    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions) override {
        StoredTexture tex{};
        tex.width = std::max(0, source_dimensions.x);
        tex.height = std::max(0, source_dimensions.y);
        tex.rgba.assign(source.begin(), source.end());
        const core::u64 id = m_next_texture_id++;
        m_textures.emplace(id, std::move(tex));
        return static_cast<Rml::TextureHandle>(id);
    }

    void ReleaseTexture(Rml::TextureHandle texture) override { m_textures.erase(static_cast<core::u64>(texture)); }

    void EnableScissorRegion(bool enable) override { m_scissor.enabled = enable; }

    void SetScissorRegion(Rml::Rectanglei region) override {
        m_scissor.x = region.Left();
        m_scissor.y = region.Top();
        m_scissor.width = region.Width();
        m_scissor.height = region.Height();
    }

private:
    RmlFrameOutput* m_frame = nullptr;
    RmlScissorRect m_scissor{};
    core::u64 m_next_geometry_id = 1u;
    core::u64 m_next_texture_id = 1u;
    ankerl::unordered_dense::map<core::u64, StoredGeometry> m_geometries{};
    ankerl::unordered_dense::map<core::u64, StoredTexture> m_textures{};
};

class RmlFontBackend final : public Rml::FontEngineInterface {
public:
    struct FaceRecord {
        core::i32 size_px = 16;
        Rml::FontMetrics metrics{};
    };

    bool LoadFontFace(const Rml::String& file_name, int, bool, Rml::Style::FontWeight) override {
        if (file_name.empty()) return false;
        m_loaded_font = m_shaper.LoadFontFile(file_name, kDefaultFontSizePx);
        return m_loaded_font;
    }

    Rml::FontFaceHandle GetFontFaceHandle(const Rml::String&, Rml::Style::FontStyle, Rml::Style::FontWeight,
                                          int size) override {
        const core::i32 clamped = std::clamp(size, kMinFontSizePx, kMaxFontSizePx);
        const auto existing = m_size_to_handle.find(clamped);
        if (existing != m_size_to_handle.end()) return existing->second;

        FaceRecord rec{};
        rec.size_px = clamped;
        rec.metrics.size = clamped;
        rec.metrics.ascent = static_cast<float>(clamped) * kFontAscentRatio;
        rec.metrics.descent = static_cast<float>(clamped) * kFontDescentRatio;
        rec.metrics.line_spacing = static_cast<float>(clamped) * kFontLineSpacingRatio;
        rec.metrics.x_height = static_cast<float>(clamped) * 0.50f;
        rec.metrics.underline_position = static_cast<float>(clamped) * kFontUnderlinePosRatio;
        rec.metrics.underline_thickness = std::max(1.0f, static_cast<float>(clamped) * kFontUnderlineThicknessRatio);

        const auto handle = static_cast<Rml::FontFaceHandle>(m_next_face_id++);
        m_faces.emplace(handle, rec);
        m_size_to_handle.emplace(clamped, handle);
        return handle;
    }

    const Rml::FontMetrics& GetFontMetrics(Rml::FontFaceHandle handle) override {
        const auto it = m_faces.find(handle);
        if (it != m_faces.end()) return it->second.metrics;
        return m_default_metrics;
    }

    int GetStringWidth(Rml::FontFaceHandle handle, Rml::StringView string, const Rml::TextShapingContext&,
                       Rml::Character) override {
        const auto it = m_faces.find(handle);
        const core::i32 size_px = it != m_faces.end() ? it->second.size_px : 16;
        return MeasureUtf8(core::StrView{string.begin(), string.size()}, size_px);
    }

    int GenerateString(Rml::RenderManager& render_manager, Rml::FontFaceHandle face_handle, Rml::FontEffectsHandle,
                       Rml::StringView string, Rml::Vector2f position, Rml::ColourbPremultiplied colour, float,
                       const Rml::TextShapingContext&, Rml::TexturedMeshList& mesh_list) override {
        const auto it = m_faces.find(face_handle);
        const core::i32 size_px = it != m_faces.end() ? it->second.size_px : 16;
        const core::i32 width_px = MeasureUtf8(core::StrView{string.begin(), string.size()}, size_px);
        if (width_px <= 0) return 0;

        Rml::Mesh mesh{};
        const float x0 = position.x;
        const float y0 = position.y - static_cast<float>(size_px) * 0.80f;
        const float x1 = x0 + static_cast<float>(width_px);
        const float y1 = y0 + static_cast<float>(size_px);
        mesh.vertices = {
            Rml::Vertex{{x0, y0}, colour, {0.0f, 0.0f}},
            Rml::Vertex{{x1, y0}, colour, {1.0f, 0.0f}},
            Rml::Vertex{{x1, y1}, colour, {1.0f, 1.0f}},
            Rml::Vertex{{x0, y1}, colour, {0.0f, 1.0f}},
        };
        mesh.indices = {0, 1, 2, 0, 2, kQuadBottomLeftIndex};

        Rml::TexturedMesh textured{};
        textured.mesh = std::move(mesh);
        textured.texture = render_manager.LoadTexture("__rml_glyph_atlas__");
        mesh_list.push_back(std::move(textured));
        return width_px;
    }

    int GetVersion(Rml::FontFaceHandle) override { return 1; }

    void ReleaseFontResources() override {
        m_faces.clear();
        m_size_to_handle.clear();
    }

    [[nodiscard]] core::i32 MeasureUtf8(core::StrView text, core::i32 size_px) const {
        if (text.empty()) return 0;
        if (m_loaded_font) {
            const ShapedRun shaped = m_shaper.ShapeUtf8(text);
            if (shaped.total_advance_x > 0.0f) {
                const float scale = static_cast<float>(size_px) / 16.0f;
                return static_cast<core::i32>(std::lround(shaped.total_advance_x * scale));
            }
        }
        // Fallback monospace advance when no TTF face is loaded in headless tests.
        const float glyph_advance = static_cast<float>(size_px) * 0.60f;
        return static_cast<core::i32>(std::lround(static_cast<float>(text.size()) * glyph_advance));
    }

private:
    TextShaper m_shaper{};
    bool m_loaded_font = false;
    core::u64 m_next_face_id = 1u;
    ankerl::unordered_dense::map<Rml::FontFaceHandle, FaceRecord> m_faces{};
    ankerl::unordered_dense::map<core::i32, Rml::FontFaceHandle> m_size_to_handle{};
    Rml::FontMetrics m_default_metrics{
        .size = 16,
        .ascent = 12.8f,
        .descent = 3.2f,
        .line_spacing = 20.0f,
        .x_height = 8.0f,
        .underline_position = 2.0f,
        .underline_thickness = 1.0f,
        .has_ellipsis = false,
    };
};

class RmlFileBackend final : public Rml::FileInterface {
public:
    void SetLoader(RmlFileLoader loader) noexcept { m_loader = loader; }

    Rml::FileHandle Open(const Rml::String& path) override {
        if (m_loader.read == nullptr) return 0;
        core::Str data{};
        const core::Str normalized = NormalizePath(path);
        if (!m_loader.read(m_loader.ctx, normalized, data)) return 0;
        const auto handle = static_cast<Rml::FileHandle>(m_next_handle++);
        m_open_files.emplace(handle, OpenFile{std::move(data), 0u});
        return handle;
    }

    void Close(Rml::FileHandle file) override { m_open_files.erase(file); }

    core::usize Read(void* buffer, core::usize size, Rml::FileHandle file) override {
        auto it = m_open_files.find(file);
        if (it == m_open_files.end() || buffer == nullptr || size == 0u) return 0u;
        OpenFile& f = it->second;
        if (f.cursor >= f.bytes.size()) return 0u;
        const core::usize avail = f.bytes.size() - f.cursor;
        const core::usize count = std::min(avail, size);
        std::memcpy(buffer, f.bytes.data() + f.cursor, count);
        f.cursor += count;
        return count;
    }

    bool Seek(Rml::FileHandle file, long offset, int origin) override {
        auto it = m_open_files.find(file);
        if (it == m_open_files.end()) return false;
        const auto len = static_cast<long>(it->second.bytes.size());
        long target = 0;
        if (origin == SEEK_SET) {
            target = offset;
        } else if (origin == SEEK_CUR) {
            target = static_cast<long>(it->second.cursor) + offset;
        } else if (origin == SEEK_END) {
            target = len + offset;
        } else {
            return false;
        }
        if (target < 0 || target > len) return false;
        it->second.cursor = static_cast<core::usize>(target);
        return true;
    }

    core::usize Tell(Rml::FileHandle file) override {
        const auto it = m_open_files.find(file);
        return it != m_open_files.end() ? it->second.cursor : 0u;
    }

    core::usize Length(Rml::FileHandle file) override {
        const auto it = m_open_files.find(file);
        return it != m_open_files.end() ? it->second.bytes.size() : 0u;
    }

private:
    struct OpenFile {
        core::Str bytes{};
        core::usize cursor = 0u;
    };

    [[nodiscard]] static core::Str NormalizePath(core::StrView raw) {
        std::vector<core::StrView> parts{};
        const bool leading_slash = !raw.empty() && raw.front() == '/';
        core::usize i = 0u;
        while (i < raw.size()) {
            while (i < raw.size() && (raw[i] == '/' || raw[i] == '\\')) ++i;
            const core::usize start = i;
            while (i < raw.size() && raw[i] != '/' && raw[i] != '\\') ++i;
            const core::StrView seg = raw.substr(start, i - start);
            if (seg.empty() || seg == ".") continue;
            if (seg == ".." && !parts.empty() && parts.back() != "..") {
                parts.pop_back();
            } else {
                parts.push_back(seg);
            }
        }
        core::Str out{};
        if (leading_slash) out.push_back('/');
        for (core::usize p = 0u; p < parts.size(); ++p) {
            if (p > 0u) out.push_back('/');
            out.append(parts[p]);
        }
        return out;
    }

    RmlFileLoader m_loader{};
    core::u64 m_next_handle = 1u;
    ankerl::unordered_dense::map<Rml::FileHandle, OpenFile> m_open_files{};
};

} // namespace

struct RmlUiHost::Impl {
    RmlSystemBackend system{};
    RmlRenderBackend render{};
    RmlFontBackend font{};
    RmlFileBackend files{};
    Rml::Context* context = nullptr;
    bool initialized = false;
};

RmlUiHost::RmlUiHost() : m_impl(std::make_unique<Impl>()) {}

RmlUiHost::~RmlUiHost() {
    Shutdown();
}

bool RmlUiHost::IsAvailable() noexcept {
    return true;
}

void RmlUiHost::SetFileLoader(RmlFileLoader loader) noexcept {
    if (m_impl) m_impl->files.SetLoader(loader);
}

bool RmlUiHost::Initialize(core::i32 viewport_width, core::i32 viewport_height, core::StrView context_name) {
    if (m_impl->initialized) Shutdown();
    Rml::SetSystemInterface(&m_impl->system);
    Rml::SetRenderInterface(&m_impl->render);
    Rml::SetFontEngineInterface(&m_impl->font);
    Rml::SetFileInterface(&m_impl->files);
    if (!Rml::Initialise()) {
        Rml::SetFileInterface(nullptr);
        Rml::SetFontEngineInterface(nullptr);
        Rml::SetRenderInterface(nullptr);
        Rml::SetSystemInterface(nullptr);
        return false;
    }
    const core::i32 w = std::max(1, viewport_width);
    const core::i32 h = std::max(1, viewport_height);
    const Rml::String name = context_name.empty() ? Rml::String{"main"} : Rml::String{context_name};
    m_impl->context = Rml::CreateContext(name, Rml::Vector2i{w, h});
    if (m_impl->context == nullptr) {
        Rml::Shutdown();
        Rml::SetFileInterface(nullptr);
        Rml::SetFontEngineInterface(nullptr);
        Rml::SetRenderInterface(nullptr);
        Rml::SetSystemInterface(nullptr);
        return false;
    }
    m_impl->initialized = true;
    return true;
}

void RmlUiHost::Shutdown() noexcept {
    if (!m_impl || !m_impl->initialized) return;
    if (m_impl->context != nullptr) {
        m_impl->context->UnloadAllDocuments();
        Rml::RemoveContext(m_impl->context->GetName());
        m_impl->context = nullptr;
    }
    Rml::Shutdown();
    Rml::SetFileInterface(nullptr);
    Rml::SetFontEngineInterface(nullptr);
    Rml::SetRenderInterface(nullptr);
    Rml::SetSystemInterface(nullptr);
    m_impl->initialized = false;
}

bool RmlUiHost::IsInitialized() const noexcept {
    return m_impl != nullptr && m_impl->initialized;
}

void RmlUiHost::Resize(core::i32 viewport_width, core::i32 viewport_height) {
    if (!IsInitialized() || m_impl->context == nullptr) return;
    m_impl->context->SetDimensions(Rml::Vector2i{std::max(1, viewport_width), std::max(1, viewport_height)});
}

void RmlUiHost::AdvanceClock(core::f64 dt_seconds) noexcept {
    if (m_impl != nullptr) m_impl->system.Advance(dt_seconds);
}

bool RmlUiHost::LoadFontFace(core::StrView font_path, bool fallback_face) const {
    if (!IsInitialized()) return false;
    return Rml::LoadFontFace(Rml::String{font_path}, fallback_face);
}

bool RmlUiHost::LoadDocument(core::StrView document_path) {
    if (!IsInitialized() || m_impl->context == nullptr || document_path.empty()) return false;
    Rml::ElementDocument* doc = m_impl->context->LoadDocument(Rml::String{document_path});
    if (doc == nullptr) return false;
    doc->Show();
    return true;
}

bool RmlUiHost::LoadDocumentFromMemory(core::StrView rml_markup) {
    if (!IsInitialized() || m_impl->context == nullptr) return false;
    Rml::ElementDocument* doc = m_impl->context->LoadDocumentFromMemory(Rml::String{rml_markup});
    if (doc == nullptr) return false;
    doc->Show();
    return true;
}

void RmlUiHost::UnloadAllDocuments() {
    if (IsInitialized() && m_impl->context != nullptr) {
        m_impl->context->UnloadAllDocuments();
    }
}

core::i32 RmlUiHost::MeasureTextWidth(core::StrView text, core::i32 font_size_px) const {
    if (!m_impl) return 0;
    return m_impl->font.MeasureUtf8(text, std::clamp(font_size_px, kMinFontSizePx, kMaxFontSizePx));
}

void RmlUiHost::UpdateAndRender(RmlFrameOutput& out_frame) {
    out_frame.ClearFrame();
    if (!IsInitialized() || m_impl->context == nullptr) return;
    m_impl->context->Update();
    m_impl->render.BeginFrame(out_frame);
    m_impl->context->Render();
    m_impl->render.EndFrame();
}

#else

struct RmlUiHost::Impl {};

RmlUiHost::RmlUiHost() : m_impl(std::make_unique<Impl>()) {}
RmlUiHost::~RmlUiHost() = default;
bool RmlUiHost::IsAvailable() noexcept {
    return false;
}
void RmlUiHost::SetFileLoader(RmlFileLoader) noexcept {}
bool RmlUiHost::Initialize(core::i32, core::i32, core::StrView) {
    return false;
}
void RmlUiHost::Shutdown() noexcept {}
bool RmlUiHost::IsInitialized() const noexcept {
    return false;
}
void RmlUiHost::Resize(core::i32, core::i32) {}
void RmlUiHost::AdvanceClock(core::f64) noexcept {}
bool RmlUiHost::LoadFontFace(core::StrView, bool) const {
    return false;
}
bool RmlUiHost::LoadDocument(core::StrView) {
    return false;
}
bool RmlUiHost::LoadDocumentFromMemory(core::StrView) {
    return false;
}
void RmlUiHost::UnloadAllDocuments() {}
core::i32 RmlUiHost::MeasureTextWidth(core::StrView, core::i32) const {
    return 0;
}
void RmlUiHost::UpdateAndRender(RmlFrameOutput& out_frame) {
    out_frame.ClearFrame();
}

#endif

void EmitRmlFrameQuads(const RmlFrameOutput& rml_frame, core::i32 viewport_width, core::i32 viewport_height,
                       core::u32 layer, sim::RenderFrameOutput& out_frame) {
    if (viewport_width <= 0 || viewport_height <= 0) return;
    const core::f32 inv_w = 1.0f / static_cast<core::f32>(viewport_width);
    const core::f32 inv_h = 1.0f / static_cast<core::f32>(viewport_height);
    constexpr core::f32 kInvByte = 1.0f / 255.0f;
    constexpr core::usize kVerticesPerTriangle = 3u;

    const auto to_vec4 = [](const RmlVertex& v) noexcept {
        return core::Vec4{static_cast<core::f32>(v.r) * kInvByte, static_cast<core::f32>(v.g) * kInvByte,
                          static_cast<core::f32>(v.b) * kInvByte, static_cast<core::f32>(v.a) * kInvByte};
    };

    for (const RmlDrawCommand& cmd : rml_frame.commands) {
        if (cmd.index_count < kVerticesPerTriangle || cmd.vertex_count == 0u) continue;
        if (cmd.vertex_offset + cmd.vertex_count > rml_frame.vertices.size()) continue;
        if (cmd.index_offset + cmd.index_count > rml_frame.indices.size()) continue;

        for (core::usize i = 0u; i + 2u < cmd.index_count; i += kVerticesPerTriangle) {
            const core::u32 ia = rml_frame.indices[cmd.index_offset + i];
            const core::u32 ib = rml_frame.indices[cmd.index_offset + i + 1u];
            const core::u32 ic = rml_frame.indices[cmd.index_offset + i + 2u];
            if (ia >= cmd.vertex_count || ib >= cmd.vertex_count || ic >= cmd.vertex_count) continue;

            const RmlVertex& va = rml_frame.vertices[cmd.vertex_offset + ia];
            const RmlVertex& vb = rml_frame.vertices[cmd.vertex_offset + ib];
            const RmlVertex& vc = rml_frame.vertices[cmd.vertex_offset + ic];

            sim::RenderTriangle tri{};
            tri.a = core::Vec2{(va.x + cmd.translate_x) * inv_w, (va.y + cmd.translate_y) * inv_h};
            tri.b = core::Vec2{(vb.x + cmd.translate_x) * inv_w, (vb.y + cmd.translate_y) * inv_h};
            tri.c = core::Vec2{(vc.x + cmd.translate_x) * inv_w, (vc.y + cmd.translate_y) * inv_h};
            tri.rgba = to_vec4(va);
            tri.rgba_b = to_vec4(vb);
            tri.rgba_c = to_vec4(vc);
            tri.has_vertex_colors = true;
            tri.layer = layer;
            out_frame.triangles.push_back(tri);
        }
    }
}

} // namespace client
