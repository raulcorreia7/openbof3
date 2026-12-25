#include <engine/core/quad_geometry.hpp>

#include "../render/renderer_internal.hpp"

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

[[nodiscard]] bool SameVertex(const Vertex& lhs, const Vertex& rhs) noexcept {
    return lhs.position == rhs.position && lhs.texel == rhs.texel && lhs.color == rhs.color;
}

TEST_CASE("renderer: quad_capacity reflects 4-vertex indexed quad budget") {
    constexpr usize kLegacySixVertexCapacity =
        std::numeric_limits<u32>::max() / (core::kQuadTriangleIndexCount * sizeof(Vertex));
    CHECK(Renderer::QuadCapacity() == kMaxIndexedQuadCapacity);
    CHECK(Renderer::QuadCapacity() > kLegacySixVertexCapacity);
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

    REQUIRE(scene.Geometry(frame, {}));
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
    REQUIRE(core::FillQuadIndices<u32>(MutSpan<u32>{indices}, kOneQuad, 0u, core::QuadOrder::LoopCCW) ==
            indices.size());

    const auto verify_quad = [&](usize batch_idx, const Vec4& expected_color) {
        const usize base = scene.batches[batch_idx].start;
        const std::array<Vertex, core::kQuadVertexCount> quad{
            scene.quad_vertices[base + 0u],
            scene.quad_vertices[base + 1u],
            scene.quad_vertices[base + 2u],
            scene.quad_vertices[base + 3u],
        };
        const auto expanded = core::QuadToTriangles(quad, core::QuadOrder::LoopCCW);
        for (usize i = 0u; i < core::kQuadTriangleIndexCount; ++i) {
            CHECK(SameVertex(scene.quad_vertices[base + indices[i]], expanded[i]));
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

    REQUIRE(scene.Geometry(frame, {}));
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
    REQUIRE(scene.Geometry(single_frame, Span<Texture>{textures}.first(1u)));
    CHECK(scene.vertices.size() == core::FullscreenTriangle().size());
    CHECK(scene.quad_vertices.empty());
    REQUIRE(scene.batches.size() == 1u);
    CHECK(scene.batches[0].present_image);
    CHECK_FALSE(scene.batches[0].indexed_quads);

    RenderFrameOutput multi_frame;
    multi_frame.images.push_back({0.0f, 0.0f, 0.5f, 0.5f, kImagePixelsWide, kImagePixelsHigh, {}, kLayerBackground});
    multi_frame.images.push_back({0.5f, 0.5f, 0.5f, 0.5f, kImagePixelsWide, kImagePixelsHigh, {}, kLayerBackground});
    REQUIRE(scene.Geometry(multi_frame, textures));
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

    REQUIRE(scene.Geometry(frame, textures));
    CHECK(scene.static_vertices.size() == kTriangleVertexCount);
    CHECK(scene.quad_vertices.size() == kOneQuad * core::kQuadVertexCount);
    CHECK(scene.vertices.empty());
    REQUIRE(scene.batches.size() == 2u);
    CHECK(scene.batches[0].use_static_vb);
    CHECK_FALSE(scene.batches[0].indexed_quads);
    CHECK_FALSE(scene.batches[1].use_static_vb);
    CHECK(scene.batches[1].indexed_quads);
}

TEST_CASE("world_scene: projects 3d meshes and depth-sorts billboard sprites with widescreen Hor+") {
    Scene scene;
    RenderFrameOutput frame;
    frame.camera.active = true;
    frame.camera.target = {0.0f, 0.0f, 0.0f};
    frame.camera.angles = {0.0f, 0.0f, 0.0f};
    frame.camera.distance = 10.0f;
    frame.camera.focal_length = 1.6f;
    frame.camera.near_plane = 0.1f;
    frame.camera.far_plane = 100.0f;
    frame.camera.allow_widescreen = true;

    SceneMesh mesh{};
    mesh.layer = 1u;
    mesh.vertices = {
        {{-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{1.0f, 0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{0.0f, 1.0f, 0.0f}, {0.5f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}},
    };
    frame.world_meshes.push_back(mesh);

    // Near sprite (z=2, red) submitted before far sprite (z=-2, blue); far must draw first.
    SceneSprite near_sp{};
    near_sp.position = {0.0f, 0.0f, 2.0f};
    near_sp.size = {2.0f, 2.0f};
    near_sp.color = {1.0f, 0.0f, 0.0f, 1.0f};
    near_sp.layer = 2u;
    SceneSprite far_sp = near_sp;
    far_sp.position = {0.0f, 0.0f, -2.0f};
    far_sp.color = {0.0f, 0.0f, 1.0f, 1.0f};
    frame.world_sprites.push_back(near_sp);
    frame.world_sprites.push_back(far_sp);

    const ankerl::unordered_dense::map<u64, WorldTextureSlot> textures;
    AppendWorldGeometry(scene, frame, {2560u, 720u}, textures);
    REQUIRE(scene.vertices.size() == 3u + 12u);
    CHECK(scene.vertices[3].color.z == doctest::Approx(1.0f));
    CHECK(scene.vertices[9].color.x == doctest::Approx(1.0f));

    // Hor+ scaling: widening viewport from 4:3 to 32:9 shrinks horizontal NDC span while preserving vertical.
    Scene wide_scene;
    Scene narrow_scene;
    AppendWorldGeometry(narrow_scene, frame, {960u, 720u}, textures);
    AppendWorldGeometry(wide_scene, frame, {2560u, 720u}, textures);
    const f32 narrow_dx = narrow_scene.vertices[1].position.x - narrow_scene.vertices[0].position.x;
    const f32 wide_dx = wide_scene.vertices[1].position.x - wide_scene.vertices[0].position.x;
    const f32 narrow_dy = narrow_scene.vertices[2].position.y - narrow_scene.vertices[0].position.y;
    const f32 wide_dy = wide_scene.vertices[2].position.y - wide_scene.vertices[0].position.y;
    CHECK(wide_dx < narrow_dx);
    CHECK(wide_dy == doctest::Approx(narrow_dy));
}

TEST_CASE("world_scene: clips quad straddling near plane and culls fully behind or far triangles") {
    Scene scene;
    RenderFrameOutput frame;
    frame.camera.active = true;
    frame.camera.target = {0.0f, 0.0f, 0.0f};
    frame.camera.angles = {0.0f, 0.0f, 0.0f};
    frame.camera.distance = 5.0f;
    frame.camera.focal_length = 1.6f;
    frame.camera.near_plane = 1.0f;
    frame.camera.far_plane = 20.0f;
    frame.camera.allow_widescreen = true;

    // Camera eye sits at z=5 looking toward -Z; near plane lies at world z=4.
    // Quad spans z=6 (behind near plane, cz=-1) to z=2 (in front, cz=3).
    SceneMesh straddle{};
    straddle.layer = 1u;
    straddle.vertices = {
        {{-1.0f, 0.0f, 6.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{1.0f, 0.0f, 6.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{1.0f, 0.0f, 2.0f}, {1.0f, 1.0f}, {0.0f, 0.0f, 1.0f, 1.0f}},
        {{-1.0f, 0.0f, 2.0f}, {0.0f, 1.0f}, {0.0f, 0.0f, 1.0f, 1.0f}},
    };
    straddle.indices = {0u, 1u, 2u, 0u, 2u, 3u};
    frame.world_meshes.push_back(straddle);

    // Fully behind near plane (z=8 => cz=-3) and fully beyond far plane (z=-30 => cz=35).
    SceneMesh culled{};
    culled.layer = 1u;
    culled.vertices = {
        {{-1.0f, 0.0f, 8.0f}, {0.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{1.0f, 0.0f, 8.0f}, {1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{0.0f, 1.0f, 9.0f}, {0.5f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{-1.0f, 0.0f, -30.0f}, {0.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{1.0f, 0.0f, -30.0f}, {1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}},
        {{0.0f, 1.0f, -32.0f}, {0.5f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}},
    };
    frame.world_meshes.push_back(culled);

    const ankerl::unordered_dense::map<u64, WorldTextureSlot> textures;
    AppendWorldGeometry(scene, frame, {1280u, 720u}, textures);

    // Tri (0,1,2) has 2 verts behind -> 1 clipped tri (3 verts); Tri (0,2,3) has 1 vert behind -> 2 tris (6 verts).
    REQUIRE(scene.vertices.size() == 9u);
    bool saw_near_clip = false;
    bool saw_mid_blend = false;
    for (const auto& v : scene.vertices) {
        CHECK(v.position.z >= 0.0f);
        CHECK(v.position.z <= 1.0f);
        if (v.position.z == doctest::Approx(0.0f)) {
            saw_near_clip = true;
            // cz=1 lies halfway between cz=-1 (red, v=0) and cz=3 (blue, v=1).
            if (v.texel.y == doctest::Approx(0.5f) && v.color.x == doctest::Approx(0.5f) &&
                v.color.z == doctest::Approx(0.5f)) {
                saw_mid_blend = true;
            }
        }
    }
    CHECK(saw_near_clip);
    CHECK(saw_mid_blend);
}

TEST_CASE("SyncWorldTextures destroys evicted GPU slots and re-uploads on revisit") {
    rhi::Device device;
    ankerl::unordered_dense::map<u64, WorldTextureSlot> cache;
    const auto make_tex = [](u64 id, u64 rev, byte r) {
        SceneTexture t{};
        t.id = id;
        t.width = 2u;
        t.height = 2u;
        t.revision = rev;
        t.rgba8.assign(16u, r);
        return t;
    };

    const std::array<SceneTexture, 2> frame1{make_tex(10u, 1u, byte{0x11}), make_tex(20u, 1u, byte{0x22})};
    REQUIRE(SyncWorldTextures(device, cache, frame1));
    CHECK(cache.size() == 2u);
    REQUIRE(cache.contains(10u));
    REQUIRE(cache.contains(20u));
    const rhi::TextureHandle h10 = cache[10u].texture.handle;
    CHECK(device.Valid(h10));

    // Evict ID 10 and insert ID 30 in the same frame; old GPU handle must be destroyed.
    const std::array<SceneTexture, 2> frame2{make_tex(20u, 1u, byte{0x22}), make_tex(30u, 1u, byte{0x33})};
    REQUIRE(SyncWorldTextures(device, cache, frame2));
    CHECK(cache.size() == 2u);
    CHECK_FALSE(cache.contains(10u));
    CHECK_FALSE(device.Valid(h10));
    CHECK(cache.contains(30u));

    // Revisit ID 10 and verify seamless re-upload.
    const std::array<SceneTexture, 2> frame3{make_tex(10u, 2u, byte{0x44}), make_tex(30u, 1u, byte{0x33})};
    REQUIRE(SyncWorldTextures(device, cache, frame3));
    CHECK(cache.size() == 2u);
    REQUIRE(cache.contains(10u));
    const rhi::TextureHandle h10_revisit = cache[10u].texture.handle;
    CHECK(device.Valid(h10_revisit));
    CHECK(cache[10u].revision == 2u);

    // Resize ID 10 in-place; old GPU handle must be replaced cleanly.
    SceneTexture resized{};
    resized.id = 10u;
    resized.width = 4u;
    resized.height = 4u;
    resized.revision = 3u;
    resized.rgba8.assign(64u, byte{0x55});
    const std::array<SceneTexture, 2> frame4{resized, make_tex(30u, 1u, byte{0x33})};
    REQUIRE(SyncWorldTextures(device, cache, frame4));
    CHECK(cache.size() == 2u);
    CHECK_FALSE(device.Valid(h10_revisit));
    CHECK(device.Valid(cache[10u].texture.handle));
    CHECK(cache[10u].texture.size.x == 4u);
    CHECK(cache[10u].texture.size.y == 4u);
    CHECK(cache[10u].revision == 3u);

    for (auto& [id, slot] : cache) {
        (void)id;
        if (slot.texture.handle) device.DestroyTexture(slot.texture.handle);
    }
    cache.clear();
}

} // namespace
