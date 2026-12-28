#pragma once

// RmlUi 6.3 host bridge: Pimpl-isolated UI document engine emitting
// renderer-agnostic draw batches and delegating text shaping to TextShaper.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <memory>
#include <vector>

namespace sim {
struct RenderFrameOutput;
} // namespace sim

namespace client {

struct RmlVertex {
    core::f32 x = 0.0f;
    core::f32 y = 0.0f;
    core::f32 u = 0.0f;
    core::f32 v = 0.0f;
    core::u8 r = 255u;
    core::u8 g = 255u;
    core::u8 b = 255u;
    core::u8 a = 255u;
};

struct RmlScissorRect {
    core::i32 x = 0;
    core::i32 y = 0;
    core::i32 width = 0;
    core::i32 height = 0;
    bool enabled = false;
};

struct RmlDrawCommand {
    core::u64 geometry_id = 0u;
    core::u64 texture_id = 0u;
    core::f32 translate_x = 0.0f;
    core::f32 translate_y = 0.0f;
    RmlScissorRect scissor{};
    core::usize vertex_offset = 0u;
    core::usize vertex_count = 0u;
    core::usize index_offset = 0u;
    core::usize index_count = 0u;
};

struct RmlFrameOutput {
    std::vector<RmlVertex> vertices{};
    std::vector<core::u32> indices{};
    std::vector<RmlDrawCommand> commands{};
    core::u64 compiled_geometry_count = 0u;
    core::u64 active_texture_count = 0u;

    void ClearFrame() noexcept {
        vertices.clear();
        indices.clear();
        commands.clear();
    }
};

struct RmlFileLoader {
    void* ctx = nullptr;
    bool (*read)(void* ctx, core::StrView path, core::Str& out_bytes) = nullptr;
};

class RmlUiHost {
public:
    RmlUiHost();
    ~RmlUiHost();

    RmlUiHost(const RmlUiHost&) = delete;
    RmlUiHost& operator=(const RmlUiHost&) = delete;

    [[nodiscard]] static bool IsAvailable() noexcept;

    void SetFileLoader(RmlFileLoader loader) noexcept;

    [[nodiscard]] bool Initialize(core::i32 viewport_width, core::i32 viewport_height,
                                  core::StrView context_name = "main");
    void Shutdown() noexcept;
    [[nodiscard]] bool IsInitialized() const noexcept;

    void Resize(core::i32 viewport_width, core::i32 viewport_height);
    void AdvanceClock(core::f64 dt_seconds) noexcept;

    [[nodiscard]] bool LoadFontFace(core::StrView font_path, bool fallback_face = false) const;
    [[nodiscard]] bool LoadDocument(core::StrView document_path);
    [[nodiscard]] bool LoadDocumentFromMemory(core::StrView rml_markup);
    void UnloadAllDocuments();

    [[nodiscard]] core::i32 MeasureTextWidth(core::StrView text, core::i32 font_size_px = 16) const;

    void UpdateAndRender(RmlFrameOutput& out_frame);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

// Converts RmlFrameOutput indexed triangles into normalized [0, 1] sim::RenderTriangle entries.
void EmitRmlFrameQuads(const RmlFrameOutput& rml_frame, core::i32 viewport_width, core::i32 viewport_height,
                       core::u32 layer, sim::RenderFrameOutput& out_frame);

} // namespace client
