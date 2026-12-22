#include <engine/base/quad_geometry.hpp>

#include "../renderer/internal.hpp"

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <tuple>
#include <vector>

namespace {

using namespace client;
using namespace client::detail;
using namespace core;
using namespace sim;

constexpr f32 kQuarterAlphaScale = 0.25f;
constexpr usize kTwoQuads = 2u;
constexpr usize kOneQuad = 1u;
constexpr u32 kLayerBackground = 0u;
constexpr u32 kLayerStatic = 1u;
constexpr u32 kLayerOverlay = 2u;
constexpr u32 kFirstTextureSlot = 1u;
constexpr u32 kSecondTextureSlot = 2u;
constexpr u32 kImagePixelsWide = 64u;
constexpr u32 kImagePixelsHigh = 32u;

[[nodiscard]] bool same_vertex(const Vertex& lhs, const Vertex& rhs) noexcept {
    return lhs.position == rhs.position && lhs.texel == rhs.texel && lhs.color == rhs.color;
}

TEST_CASE("renderer: quad_capacity reflects 4-vertex indexed quad budget") {
    constexpr usize kLegacySixVertexCapacity =
        std::numeric_limits<u32>::max() / (core::kQuadTriangleIndexCount * sizeof(Vertex));
    CHECK(Renderer::quad_capacity() == kMaxIndexedQuadCapacity);
    CHECK(Renderer::quad_capacity() > kLegacySixVertexCapacity);
}

TEST_CASE("scene: quads emit 4 shared vertices per quad and match LoopCCW expansion") {
    Scene scene;
    CHECK(scene.empty());

    RenderFrameOutput frame;
    const Vec4 q0_color{0.2f, 0.4f, 0.6f, 0.8f};
    const Vec4 q1_color{1.0f, 0.5f, 0.25f, 0.8f};
    frame.quads.push_back(RenderQuad2D{.x = 0.1f,
                                       .y = 0.2f,
                                       .w = 0.3f,
                                       .h = 0.4f,
                                       .rgba = q0_color,
                                       .layer = kLayerOverlay,
                                       .blend = BlendMode::Alpha});
    frame.quads.push_back(RenderQuad2D{.x = 0.5f,
                                       .y = 0.2f,
                                       .w = 0.2f,
                                       .h = 0.5f,
                                       .rgba = q1_color,
                                       .layer = kLayerOverlay,
                                       .blend = BlendMode::QuarterAdditive});

    REQUIRE(scene.geometry(frame, {}));
    CHECK_FALSE(scene.empty());
    CHECK(scene.vertices.empty());
    CHECK(scene.static_vertices.empty());
    CHECK(scene.quad_vertices.size() == kTwoQuads * core::kQuadVertexCount);

    REQUIRE(scene.batches.size() == 2u);
    CHECK(scene.batches[0].indexed_quads);
    CHECK(scene.batches[0].start == 0u);
    CHECK(scene.batches[0].count == kOneQuad * core::kQuadVertexCount);
    CHECK(scene.batches[1].indexed_quads);
    CHECK(scene.batches[1].start == core::kQuadVertexCount);
    CHECK(scene.batches[1].count == kOneQuad * core::kQuadVertexCount);

    std::array<u32, core::kQuadTriangleIndexCount> indices{};
    REQUIRE(core::fill_quad_indices<u32>(MutSpan<u32>{indices}, kOneQuad, 0u, core::QuadOrder::LoopCCW) ==
            indices.size());

    const auto verify_quad = [&](usize batch_idx, const Vec4& expected_color) {
        const usize base = scene.batches[batch_idx].start;
        const std::array<Vertex, core::kQuadVertexCount> quad{
            scene.quad_vertices[base + 0u],
            scene.quad_vertices[base + 1u],
            scene.quad_vertices[base + 2u],
            scene.quad_vertices[base + 3u],
        };
        const auto expanded = core::quad_to_triangles(quad, core::QuadOrder::LoopCCW);
        for (usize i = 0u; i < core::kQuadTriangleIndexCount; ++i) {
            CHECK(same_vertex(scene.quad_vertices[base + indices[i]], expanded[i]));
        }
        CHECK(quad[0].color == expected_color);
    };

    verify_quad(0u, q0_color);
    verify_quad(1u, Vec4{q1_color.x, q1_color.y, q1_color.z, q1_color.w * kQuarterAlphaScale});
}

TEST_CASE("scene: dynamic triangles and quads on same layer stay separate and ordered") {
    Scene scene;
    RenderFrameOutput frame;
    frame.triangles.push_back({{0.0f, 0.0f}, {0.5f, 0.0f}, {0.0f, 0.5f}, Vec4{1.0f}, kLayerBackground});
    frame.quads.push_back(RenderQuad2D{.x = 0.25f,
                                       .y = 0.25f,
                                       .w = 0.5f,
                                       .h = 0.5f,
                                       .rgba = Vec4{0.5f},
                                       .layer = kLayerBackground,
                                       .blend = BlendMode::Alpha});
    frame.quads.push_back(RenderQuad2D{.x = 0.0f,
                                       .y = 0.0f,
                                       .w = 0.1f,
                                       .h = 0.1f,
                                       .rgba = Vec4{0.25f},
                                       .layer = kLayerBackground,
                                       .blend = BlendMode::Alpha});

    REQUIRE(scene.geometry(frame, {}));
    CHECK(scene.vertices.size() == kTriangleVertexCount);
    CHECK(scene.quad_vertices.size() == kTwoQuads * core::kQuadVertexCount);

    REQUIRE(scene.batches.size() == 2u);
    std::ranges::sort(scene.batches, {}, [](const Batch& batch) {
        return std::tuple{batch.layer, !batch.depth_write, !batch.use_static_vb, batch.order};
    });
    CHECK_FALSE(scene.batches[0].indexed_quads);
    CHECK(scene.batches[0].count == kTriangleVertexCount);
    CHECK(scene.batches[1].indexed_quads);
    CHECK(scene.batches[1].count == kTwoQuads * core::kQuadVertexCount);
}

TEST_CASE("scene: fullscreen image keeps single triangle while multi-image uses indexed quads") {
    Scene scene;
    std::array<Texture, 2u> textures{};
    textures[0].handle = TextureHandle{kFirstTextureSlot, 1u};
    textures[1].handle = TextureHandle{kSecondTextureSlot, 1u};

    RenderFrameOutput single_frame;
    single_frame.images.push_back({0.0f, 0.0f, 1.0f, 1.0f, kImagePixelsWide, kImagePixelsHigh, {}, kLayerBackground});
    REQUIRE(scene.geometry(single_frame, Span<Texture>{textures}.first(1u)));
    CHECK(scene.vertices.size() == core::fullscreen_triangle().size());
    CHECK(scene.quad_vertices.empty());
    REQUIRE(scene.batches.size() == 1u);
    CHECK(scene.batches[0].present_image);
    CHECK_FALSE(scene.batches[0].indexed_quads);

    RenderFrameOutput multi_frame;
    multi_frame.images.push_back({0.0f, 0.0f, 0.5f, 0.5f, kImagePixelsWide, kImagePixelsHigh, {}, kLayerBackground});
    multi_frame.images.push_back({0.5f, 0.5f, 0.5f, 0.5f, kImagePixelsWide, kImagePixelsHigh, {}, kLayerBackground});
    REQUIRE(scene.geometry(multi_frame, textures));
    CHECK(scene.vertices.empty());
    CHECK(scene.quad_vertices.size() == kTwoQuads * core::kQuadVertexCount);
    REQUIRE(scene.batches.size() == 2u);
    CHECK(scene.batches[0].indexed_quads);
    CHECK_FALSE(scene.batches[0].present_image);
    CHECK(scene.batches[1].indexed_quads);
    CHECK_FALSE(scene.batches[1].present_image);
}

TEST_CASE("scene: static terrain cache stays isolated from indexed quad stream") {
    Scene scene;
    std::array<Texture, 1u> textures{};
    textures[0].handle = TextureHandle{kFirstTextureSlot, 1u};

    RenderFrameOutput frame;
    frame.images.push_back({0.0f, 0.0f, 0.0f, 0.0f, kImagePixelsWide, kImagePixelsHigh, {}, kLayerBackground});
    RenderTriangle terrain{};
    terrain.a = {0.0f, 0.0f};
    terrain.b = {1.0f, 0.0f};
    terrain.c = {0.0f, 1.0f};
    terrain.rgba = Vec4{1.0f};
    terrain.layer = kLayerStatic;
    terrain.texture = kFirstTextureSlot;
    frame.triangles.push_back(terrain);
    frame.quads.push_back(RenderQuad2D{.x = 0.1f,
                                       .y = 0.1f,
                                       .w = 0.2f,
                                       .h = 0.2f,
                                       .rgba = Vec4{1.0f},
                                       .layer = kLayerStatic,
                                       .blend = BlendMode::Alpha});

    REQUIRE(scene.geometry(frame, textures));
    CHECK(scene.static_vertices.size() == kTriangleVertexCount);
    CHECK(scene.quad_vertices.size() == kOneQuad * core::kQuadVertexCount);
    CHECK(scene.vertices.empty());
    REQUIRE(scene.batches.size() == 2u);
    CHECK(scene.batches[0].use_static_vb);
    CHECK_FALSE(scene.batches[0].indexed_quads);
    CHECK_FALSE(scene.batches[1].use_static_vb);
    CHECK(scene.batches[1].indexed_quads);
}

} // namespace
