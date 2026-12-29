#include <engine/client/render/shader_library.hpp>
#include <engine/client/render/visual_fx.hpp>
#include <engine/client/render/weather_particles.hpp>
#include <engine/core/quad_geometry.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/mount.hpp>

#include "../render/renderer_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <tuple>
#include <type_traits>
#include <vector>

namespace {

using namespace client;
using namespace client::internal;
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
    CHECK(scene.Empty());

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
    CHECK_FALSE(scene.Empty());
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
    SortSceneBatches(scene);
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

TEST_CASE("world_scene: camera uniform, transform normalization, retained vertices, and hyperbolic depth match GPU") {
    SceneCamera cam{};
    cam.active = true;
    cam.target = {2.0f, 1.0f, -3.0f};
    cam.angles = {0.0f, 0.0f, 0.0f};
    cam.distance = 8.0f;
    cam.focal_length = 1.6f;
    cam.near_plane = 0.5f;
    cam.far_plane = 100.5f;
    cam.allow_widescreen = true;

    const WorldCameraBasis basis = BuildWorldCameraBasis(cam, {1280u, 720u});
    const std::array<f32, 16> zero_model{};
    const WorldCameraUniform u_id =
        BuildWorldCameraUniform(basis, {256.0f, 128.0f}, NormalizeModelTransform(zero_model));
    CHECK(u_id.eye_and_focal_x.x == doctest::Approx(2.0f));
    CHECK(u_id.eye_and_focal_x.y == doctest::Approx(1.0f));
    CHECK(u_id.eye_and_focal_x.z == doctest::Approx(5.0f));
    CHECK(u_id.eye_and_focal_x.w == doctest::Approx(basis.focal_x));
    CHECK(u_id.right_and_focal_y.w == doctest::Approx(basis.focal_y));
    CHECK(u_id.up_and_near.w == doctest::Approx(0.5f));
    CHECK(u_id.forward_and_far.w == doctest::Approx(100.5f));
    CHECK(u_id.uv_scale.x == doctest::Approx(256.0f));
    CHECK(u_id.uv_scale.y == doctest::Approx(128.0f));
    CHECK(u_id.model[0] == doctest::Approx(1.0f));
    CHECK(u_id.model[5] == doctest::Approx(1.0f));
    CHECK(u_id.model[10] == doctest::Approx(1.0f));
    CHECK(u_id.model[15] == doctest::Approx(1.0f));

    std::array<f32, 16> custom_model = u_id.model;
    custom_model[12] = 4.0f;
    const WorldCameraUniform u_custom =
        BuildWorldCameraUniform(basis, {1.0f, 1.0f}, NormalizeModelTransform(custom_model));
    CHECK(u_custom.model[12] == doctest::Approx(4.0f));

    SceneMesh mesh{};
    mesh.blend = BlendMode::QuarterAdditive;
    mesh.vertices = {
        {{1.0f, 2.0f, 3.0f}, {0.25f, 0.75f}, {0.8f, 0.6f, 0.4f, 1.0f}},
    };
    std::vector<Vertex> gpu_verts;
    FillRetainedMeshVertices(mesh, gpu_verts);
    REQUIRE(gpu_verts.size() == 1u);
    CHECK(gpu_verts[0].position == Vec3{1.0f, 2.0f, 3.0f});
    CHECK(gpu_verts[0].texel == Vec2{0.25f, 0.75f});
    CHECK(gpu_verts[0].color.w == doctest::Approx(kQuarterAlphaScale));

    // Verify CPU sprite depth matches GPU scene_world.vert clip_z / cz formula at mid-depth (world z=-3 => cz=8).
    Scene scene;
    RenderFrameOutput frame;
    frame.camera = cam;
    SceneSprite sp{};
    sp.position = {2.0f, 1.0f, -3.0f};
    sp.size = {1.0f, 1.0f};
    sp.pivot = {0.5f, 0.5f};
    frame.world_sprites.push_back(sp);
    const ankerl::unordered_dense::map<u64, WorldTextureSlot> textures;
    AppendWorldGeometry(scene, frame, {1280u, 720u}, textures);
    REQUIRE(scene.vertices.size() == 6u);
    const f32 cz = 8.0f;
    const f32 expected_z = ((cz - cam.near_plane) * cam.far_plane) / ((cam.far_plane - cam.near_plane) * cz);
    CHECK(scene.vertices[0].position.z == doctest::Approx(expected_z));
}

TEST_CASE("renderer: ClampRenderExtentToLimit preserves aspect ratio under max texture limit") {
    CHECK(ClampRenderExtentToLimit(UVec2{1280u, 720u}, 8192u) == UVec2{1280u, 720u});
    CHECK(ClampRenderExtentToLimit(UVec2{16384u, 9216u}, 8192u) == UVec2{8192u, 4608u});
    CHECK(ClampRenderExtentToLimit(UVec2{4608u, 16384u}, 8192u) == UVec2{2304u, 8192u});
    CHECK(ClampRenderExtentToLimit(UVec2{1280u, 720u}, 0u) == UVec2{1280u, 720u});
}

TEST_CASE("renderer: Texture::Resize clears stale size on failed allocation and recovers cleanly") {
    Device device;
    if (!device.IsReady()) return;
    const rhi::DeviceCapabilities caps = Device::Capabilities();

    Texture tex{};
    CHECK_FALSE(tex.Resize(device, UVec2{caps.max_texture_dim + 1u, 16u}, true));
    CHECK_FALSE(tex.handle.Valid());
    CHECK(tex.size == UVec2{0u, 0u});

    REQUIRE(tex.Resize(device, UVec2{16u, 16u}, true));
    CHECK(tex.handle.Valid());
    CHECK(tex.size == UVec2{16u, 16u});
    device.DestroyTexture(tex.handle);
    tex.handle = {};
}

TEST_CASE("scene: alternating translucent + fade ordering, 32-bit layers, and opaque-only range sort") {
    Scene scene;
    const auto make_batch = [&](i32 layer, u32 order, bool opaque, u32 tex_idx,
                                sim::BlendMode blend = BlendMode::Alpha) {
        Batch b{};
        b.layer = layer;
        b.image = TextureHandle{tex_idx, 1u};
        b.start = static_cast<usize>(order) * 3u;
        b.count = 3u;
        b.blend = blend;
        b.depth_test = opaque;
        b.depth_write = opaque;
        b.use_nearest_sampler = true;
        b.reorderable_opaque = IsReorderableOpaqueBatch(blend, opaque, opaque, false, false);
        b.order = order;
        return b;
    };

    // 1. Alternating translucent + opaque + fade on the SAME layer (layer 20 > 15 to prove no 4-bit truncation!):
    //    Translucent(0) -> Opaque(1) -> Translucent(2) -> Fade(3) -> Translucent(4).
    //    Exact submission order MUST be preserved; opaque(1) must NOT jump ahead of translucent(0),
    //    and fade(3) must stay strictly between translucent(2) and translucent(4).
    scene.batches = {
        make_batch(20, 0u, false, 1u, BlendMode::Alpha),
        make_batch(20, 1u, true, 2u, BlendMode::Alpha),
        make_batch(20, 2u, false, 3u, BlendMode::Additive),
        make_batch(20, 3u, false, 0u, BlendMode::Alpha), // screen fade
        make_batch(20, 4u, false, 4u, BlendMode::Alpha),
    };
    SortSceneBatches(scene);
    REQUIRE(scene.batches.size() == 5u);
    CHECK(scene.batches[0].order == 0u);
    CHECK(scene.batches[1].order == 1u);
    CHECK(scene.batches[2].order == 2u);
    CHECK(scene.batches[3].order == 3u);
    CHECK(scene.batches[4].order == 4u);

    // 2. Full signed 32-bit layers (negative, >15, >1000) sort accurately without 4-bit wrap.
    scene.batches = {
        make_batch(1024, 0u, false, 1u),
        make_batch(-5, 1u, false, 2u),
        make_batch(16, 2u, false, 3u),
        make_batch(0, 3u, false, 4u),
    };
    SortSceneBatches(scene);
    CHECK(scene.batches[0].layer == -5);
    CHECK(scene.batches[1].layer == 0);
    CHECK(scene.batches[2].layer == 16);
    CHECK(scene.batches[3].layer == 1024);

    // 3. Contiguous reorderable opaque run groups identical textures WITHOUT crossing a translucent barrier.
    scene.batches = {
        make_batch(1, 0u, true, 10u), make_batch(1, 1u, true, 20u),
        make_batch(1, 2u, true, 10u), make_batch(1, 3u, false, 99u), // translucent barrier
        make_batch(1, 4u, true, 10u),
    };
    SortSceneBatches(scene);
    CHECK(scene.batches[0].image.index == 10u);
    CHECK(scene.batches[1].image.index == 10u);
    CHECK(scene.batches[2].image.index == 20u);
    CHECK(scene.batches[3].order == 3u);
    CHECK(scene.batches[4].order == 4u);
}

TEST_CASE("scene: adjacent UI draw merging compares full state (pipeline, texture, sampler, blend, scissor)") {
    Scene scene;
    const auto make_ui = [&](usize start, TextureHandle tex, bool nearest, sim::BlendMode blend, bool has_sc,
                             ScissorRect sc, bool flash = false) {
        Batch b{};
        b.layer = kUiOverlayMinLayer;
        b.image = tex;
        b.start = start;
        b.count = core::kQuadVertexCount;
        b.indexed_quads = true;
        b.blend = blend;
        b.solid_flash = flash;
        b.use_nearest_sampler = nearest;
        b.has_scissor = has_sc;
        b.scissor = sc;
        return b;
    };
    const TextureHandle t1{1u, 1u};
    const TextureHandle t2{2u, 1u};
    const ScissorRect sc_a{0, 0, 100u, 100u};
    const ScissorRect sc_b{10, 10, 80u, 80u};

    // Compatible adjacent UI draws merge; any difference in texture, sampler, blend, flash, or scissor splits.
    scene.batches = {
        make_ui(0u, t1, true, BlendMode::Alpha, true, sc_a),
        make_ui(4u, t1, true, BlendMode::Alpha, true, sc_a),            // merges into [0]
        make_ui(8u, t1, false, BlendMode::Alpha, true, sc_a),           // different sampler
        make_ui(12u, t1, false, BlendMode::Additive, true, sc_a),       // different blend
        make_ui(16u, t2, false, BlendMode::Additive, true, sc_a),       // different texture
        make_ui(20u, t2, false, BlendMode::Additive, true, sc_b),       // different scissor
        make_ui(24u, t2, false, BlendMode::Additive, true, sc_b, true), // different pipeline (flash)
    };
    MergeAdjacentCompatibleBatches(scene);
    REQUIRE(scene.batches.size() == 6u);
    CHECK(scene.batches[0].start == 0u);
    CHECK(scene.batches[0].count == 2u * core::kQuadVertexCount);
    CHECK(scene.batches[1].use_nearest_sampler == false);
    CHECK(scene.batches[2].blend == BlendMode::Additive);
    CHECK(scene.batches[3].image == t2);
    CHECK(scene.batches[4].scissor.x == 10);
    CHECK(scene.batches[5].solid_flash);
}

TEST_CASE("renderer: texture cache keys by (asset_id, generation) instead of raw address") {
    Device device;
    if (!device.IsReady()) return;

    Texture tex{};
    std::vector<byte> buf(4u * 4u * 4u, byte{0x33u});
    device.ResetUploadStats();

    // First upload with (asset_id=7, gen=1) uploads once.
    REQUIRE(tex.UploadAsset(device, TextureAssetKey{7u, 1u}, {4u, 4u}, ByteSpan{buf}));
    CHECK(device.GetUploadStats().texture_uploads == 1u);

    // Same (asset_id, generation) hits cache with zero upload / zero hashing.
    REQUIRE(tex.UploadAsset(device, TextureAssetKey{7u, 1u}, {4u, 4u}, ByteSpan{buf}));
    CHECK(device.GetUploadStats().texture_uploads == 1u);

    // Mutate buffer IN PLACE at the EXACT same address & size, bump generation -> MUST re-upload!
    buf[0] = byte{0x99u};
    REQUIRE(tex.UploadAsset(device, TextureAssetKey{7u, 2u}, {4u, 4u}, ByteSpan{buf}));
    CHECK(device.GetUploadStats().texture_uploads == 2u);

    // RenderImage::view at the same address & size with mutated pixels must also upload (no pointer-ABA skip).
    sim::RenderImage img{};
    img.width = 4u;
    img.height = 4u;
    img.view = ByteSpan{buf};
    buf[0] = byte{0xAAu};
    REQUIRE(tex.Upload(device, img));
    CHECK(device.GetUploadStats().texture_uploads == 3u);
    buf[0] = byte{0xBBu};
    REQUIRE(tex.Upload(device, img));
    CHECK(device.GetUploadStats().texture_uploads == 4u);

    device.DestroyTexture(tex.handle);
    tex.handle = {};
}

TEST_CASE("hd2d_post: software rasterizer culls HDR/bloom and UMA selects quarter-res bloom") {
    rhi::DeviceCapabilities discrete{};
    discrete.supports_hdr_float = true;
    discrete.supports_compute = true;
    discrete.supports_depth_mrt = true;
    CHECK(ResolveBloomDownsampleDivisor(discrete) == 2u);

    rhi::DeviceCapabilities uma = discrete;
    uma.is_handheld_apu = true;
    CHECK(ResolveBloomDownsampleDivisor(uma) == 4u);

    rhi::DeviceCapabilities sw = discrete;
    sw.is_software_rasterizer = true;

    const Hd2dPostConfig balanced = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    const Hd2dPassPlan uma_plan = PlanHd2dPasses(balanced, 1280u, 720u, uma);
    REQUIRE(!uma_plan.passes.empty());
    CHECK(uma_plan.passes.front().kind == Hd2dPassKind::BloomExtract);
    CHECK(uma_plan.passes.front().target_width_px == 320u);
    CHECK(uma_plan.passes.front().target_height_px == 180u);

    const Hd2dPostConfig sw_eff = ResolveEffectivePostConfig(balanced, sw);
    CHECK_FALSE(sw_eff.bloom.enabled);
    CHECK_FALSE(sw_eff.diorama_details);
}

TEST_CASE("renderer: 4:3 Diorama UI isolation, target retirement, and oversized internal_res clamp") {
    Renderer renderer;
    if (!renderer.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;

    DisplayConfig classic43{};
    classic43.aspect_mode = DisplayAspectMode::Classic4x3;
    renderer.SetDisplayConfig(classic43);

    Hd2dPostConfig diorama = MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp);
    diorama.diorama_details = true;
    diorama.bloom.enabled = true;
    renderer.SetPostConfig(diorama);

    RenderFrameOutput frame{};
    frame.camera.active = true;
    frame.camera.target = {0.0f, 0.0f, 0.0f};
    frame.camera.angles = {0.0f, 0.0f, 0.0f};
    frame.camera.distance = 8.0f;
    frame.camera.focal_length = 1.6f;
    frame.camera.near_plane = 0.5f;
    frame.camera.far_plane = 100.0f;
    SceneSprite sp{};
    sp.position = {0.0f, 0.0f, 0.0f};
    sp.size = {1.0f, 1.0f};
    frame.world_sprites.push_back(sp);
    frame.quads.push_back(RenderQuad2D{
        .x = 0.05f,
        .y = 0.05f,
        .w = 0.25f,
        .h = 0.15f,
        .rgba = Vec4{0.1f, 0.2f, 0.8f, 0.9f},
        .layer = kUiOverlayMinLayer,
        .blend = BlendMode::Alpha,
    });

    CHECK(renderer.Draw(frame, 320u, 240u));

    // Switching back to ClassicCrisp retires HDR targets cleanly and continues drawing.
    renderer.SetPostConfig(MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp));
    CHECK(renderer.Draw(frame, 320u, 240u));

    // Oversized custom internal resolution clamps safely to caps.max_texture_dim.
    const u32 over_limit = renderer.Caps().max_texture_dim + 1024u;
    DisplayConfig oversized = classic43;
    oversized.internal_res = InternalResolution{0u, over_limit, 240u};
    renderer.SetDisplayConfig(oversized);
    CHECK(renderer.Draw(frame, 320u, 240u));
}

TEST_CASE("shader_library: assets_shaders_precedence_and_post_pass_validation") {
    auto to_bytes = [](StrView text) {
        return std::vector<byte>{reinterpret_cast<const byte*>(text.data()),
                                 reinterpret_cast<const byte*>(text.data() + text.size())};
    };

    const StrView key = "scene/scene.frag";
    const StrView embedded = FindEmbeddedShader(key).value_or(StrView{});
    REQUIRE(!embedded.empty());

    auto mount = io::MakeMemoryMount({
        {"assets/shaders/scene/scene.frag", to_bytes("// semantic override\n")},
        {"shaders/scene/scene.frag", to_bytes("// legacy override\n")},
        {"shaders/post/present_linear.frag", to_bytes("// legacy fallback\n")},
        {"assets/shaders/post/custom_a.frag", to_bytes("// pass a\n")},
        {"assets/shaders/post/custom_b.frag", to_bytes("// pass b\n")},
        {"assets/shaders/post_pass.toml", to_bytes(R"(
[[passes]]
id = "pass_b"
shader = "post/custom_b.frag"
after = "pass_a"
before = "before_ui"
budget_ms = 0.75
render_targets = 1

[[passes]]
id = "pass_a"
shader = "post/custom_a.frag"
anchor = "after_tonemap"
budget_ms = 1.0
render_targets = 2
)")},
    });
    REQUIRE(mount.has_value());
    io::Vfs vfs;
    vfs.Add(*mount);

    // 1. assets/shaders/<id> wins over legacy shaders/<id>, and legacy fallback still works.
    ShaderResolveResult resolved{};
    CHECK(ResolveShaderSource(ShaderResolveRequest{key, {}, &vfs, embedded}, resolved));
    CHECK(resolved.overridden);
    CHECK(resolved.path == "assets/shaders/scene/scene.frag");
    CHECK(resolved.source == "// semantic override\n");

    CHECK(ResolveShaderSource(ShaderResolveRequest{"post/present_linear.frag", {}, &vfs, embedded}, resolved));
    CHECK(resolved.overridden);
    CHECK(resolved.path == "shaders/post/present_linear.frag");
    CHECK(resolved.source == "// legacy fallback\n");

    // 2. Valid post_pass.toml sorts topologically (pass_a before pass_b) and tracks aggregate budget.
    Str err;
    const auto manifest = LoadValidatedPostPassManifest(vfs, "post_pass.toml", {}, &err);
    REQUIRE_MESSAGE(manifest.has_value(), err);
    CHECK(manifest->path == "assets/shaders/post_pass.toml");
    REQUIRE(manifest->ordered_passes.size() == 2u);
    CHECK(manifest->ordered_passes[0].id == "pass_a");
    CHECK(manifest->ordered_passes[1].id == "pass_b");
    CHECK(manifest->total_budget_ms == doctest::Approx(1.75f));
    CHECK(manifest->total_render_targets == 3u);

    // 3. Reject missing anchors.
    const auto bad_anchor = ParseAndValidatePostPassToml(R"(
[[passes]]
id = "bloom_mod"
shader = "post/custom_a.frag"
anchor = "missing_anchor"
budget_ms = 0.5
)");
    CHECK_FALSE(bad_anchor.has_value());
    CHECK(bad_anchor.error() == PostPassValidationError::MissingAnchor);

    // 4. Reject dependency cycles (2-node and self-loop).
    const auto cycle = ParseAndValidatePostPassToml(R"(
[[passes]]
id = "a"
shader = "post/custom_a.frag"
after = "b"
budget_ms = 0.5

[[passes]]
id = "b"
shader = "post/custom_b.frag"
after = "a"
budget_ms = 0.5
)");
    CHECK_FALSE(cycle.has_value());
    CHECK(cycle.error() == PostPassValidationError::DependencyCycle);

    const auto self_cycle = ParseAndValidatePostPassToml(R"(
[[passes]]
id = "self"
shader = "post/custom_a.frag"
after = "self"
budget_ms = 0.25
)");
    CHECK_FALSE(self_cycle.has_value());
    CHECK(self_cycle.error() == PostPassValidationError::DependencyCycle);

    // 5. Reject over-budget passes (single pass > 2ms and total > 4ms).
    const auto over_single = ParseAndValidatePostPassToml(R"(
[[passes]]
id = "heavy"
shader = "post/custom_a.frag"
anchor = "after_tonemap"
budget_ms = 2.5
)");
    CHECK_FALSE(over_single.has_value());
    CHECK(over_single.error() == PostPassValidationError::BudgetExceeded);

    const auto over_total = ParseAndValidatePostPassToml(R"(
[[passes]]
id = "p1"
shader = "post/custom_a.frag"
anchor = "after_tonemap"
budget_ms = 1.5

[[passes]]
id = "p2"
shader = "post/custom_a.frag"
anchor = "after_tonemap"
budget_ms = 1.5

[[passes]]
id = "p3"
shader = "post/custom_a.frag"
anchor = "after_tonemap"
budget_ms = 1.5
)");
    CHECK_FALSE(over_total.has_value());
    CHECK(over_total.error() == PostPassValidationError::BudgetExceeded);
}

TEST_CASE("renderer: owned scene_color cache skips static HDR re-render while UI redraws and invalidates cleanly") {
    Renderer renderer;
    if (!renderer.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;
    if (renderer.Caps().is_software_rasterizer || !rhi::HasHdrTargetSupport(renderer.Caps())) return;

    Hd2dPostConfig post = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    post.bloom.enabled = true;
    renderer.SetPostConfig(post);

    RenderFrameOutput frame{};
    frame.camera.active = true;
    frame.camera.target = {0.0f, 0.0f, 0.0f};
    frame.camera.distance = 8.0f;
    frame.camera.focal_length = 1.6f;
    frame.camera.near_plane = 0.5f;
    frame.camera.far_plane = 100.0f;
    frame.environment.hd_lighting = true;
    SceneSprite sp{};
    sp.position = {0.0f, 0.0f, 0.0f};
    sp.size = {1.0f, 1.0f};
    frame.world_sprites.push_back(sp);
    frame.quads.push_back(RenderQuad2D{
        .x = 0.05f,
        .y = 0.05f,
        .w = 0.20f,
        .h = 0.12f,
        .rgba = Vec4{0.2f, 0.4f, 0.9f, 0.95f},
        .layer = kUiOverlayMinLayer,
        .blend = BlendMode::Alpha,
    });

    // Frame 1: initial HDR render populates owned scene_color (miss).
    REQUIRE(renderer.Draw(frame, 320u, 240u));
    const u64 misses_after_1 = renderer.SceneColorCacheMisses();
    const u64 hits_after_1 = renderer.SceneColorCacheHits();
    CHECK(misses_after_1 == 1u);
    CHECK(hits_after_1 == 0u);

    // Frame 2: static world with CHANGED UI quad -> skips HDR/bloom re-render (cache HIT) while UI redraws & presents.
    frame.quads[0].x = 0.25f;
    frame.quads[0].rgba = Vec4{0.9f, 0.2f, 0.2f, 0.95f};
    REQUIRE(renderer.Draw(frame, 320u, 240u));
    CHECK(renderer.SceneColorCacheHits() == 1u);
    CHECK(renderer.SceneColorCacheMisses() == 1u);

    // Frame 3: moving FX (active combat motif particles / impact pulse) invalidates cache.
    const VisualViewportCoord anchor = renderer.VisualFx().MapScreen(160.0f, 120.0f);
    const VisualMotifDesc motif = MakeCombatMotif(CombatMotifId::FireBurst, CombatMotifParams{.anchor = anchor});
    CHECK(renderer.VisualFx().Dispatch(motif, renderer.WeatherParticles()).emitted_particles > 0u);
    REQUIRE(renderer.Draw(frame, 320u, 240u));
    CHECK(renderer.SceneColorCacheMisses() == 2u);

    // Clear FX, settle static frame, then verify resize and ReloadShaders both invalidate cache.
    renderer.VisualFx().Reset();
    renderer.WeatherParticles().Clear();
    REQUIRE(renderer.Draw(frame, 320u, 240u));
    const u64 misses_settled = renderer.SceneColorCacheMisses();
    REQUIRE(renderer.Draw(frame, 320u, 240u));
    CHECK(renderer.SceneColorCacheHits() >= 2u);

    REQUIRE(renderer.Draw(frame, 640u, 480u));
    CHECK(renderer.SceneColorCacheMisses() == misses_settled + 1u);

    REQUIRE(renderer.ReloadShaders());
    REQUIRE(renderer.Draw(frame, 640u, 480u));
    CHECK(renderer.SceneColorCacheMisses() == misses_settled + 2u);
}

TEST_CASE(
    "display_layout: 4:3 zero-overscan UI isolation and ScreenToLogical match across direct and offscreen paths") {
    DisplayInput wide169{};
    wide169.drawable_width = 1280;
    wide169.drawable_height = 720;
    wide169.logical_width = 1280;
    wide169.logical_height = 720;

    // Direct 16:9 path (uses_offscreen_target == false) vs pillarboxed 4:3 offscreen path (uses_offscreen_target ==
    // true).
    const ViewportPlan direct_plan =
        ResolveViewportPlan(wide169, DisplayConfig{.aspect_mode = DisplayAspectMode::Auto});
    const ViewportPlan offscreen_plan =
        ResolveViewportPlan(wide169, DisplayConfig{.aspect_mode = DisplayAspectMode::Classic4x3});
    CHECK_FALSE(direct_plan.uses_offscreen_target);
    CHECK(offscreen_plan.uses_offscreen_target);

    const UiIsolationPlan iso_direct = ResolveUiIsolationPlan(direct_plan, UiIsolationMode::Classic4x3ZeroOverscan);
    const UiIsolationPlan iso_offscreen =
        ResolveUiIsolationPlan(offscreen_plan, UiIsolationMode::Classic4x3ZeroOverscan);
    CHECK(iso_direct.zero_overscan);
    CHECK(iso_offscreen.zero_overscan);
    CHECK(iso_direct.logical_size == UVec2{320u, 240u});
    CHECK(iso_offscreen.logical_size == UVec2{320u, 240u});
    CHECK(iso_direct.active_rect == DisplayRectPx{160, 0, 960, 720});
    CHECK(iso_offscreen.active_rect == DisplayRectPx{160, 0, 960, 720});

    // Center, top-left of 4:3 region, and left pillarbox margin map identically across direct & offscreen paths.
    const LogicalHitCoord center_direct =
        ScreenToLogical(Vec2{640.0f, 360.0f}, direct_plan, UiIsolationMode::Classic4x3ZeroOverscan);
    const LogicalHitCoord center_off =
        ScreenToLogical(Vec2{640.0f, 360.0f}, offscreen_plan, UiIsolationMode::Classic4x3ZeroOverscan);
    CHECK(center_direct.inside);
    CHECK(center_off.inside);
    CHECK(center_direct.logical.x == doctest::Approx(160.0f));
    CHECK(center_direct.logical.y == doctest::Approx(120.0f));
    CHECK(center_off.logical.x == doctest::Approx(center_direct.logical.x));
    CHECK(center_off.logical.y == doctest::Approx(center_direct.logical.y));

    const LogicalHitCoord corner_direct =
        ScreenToLogical(Vec2{160.0f, 0.0f}, direct_plan, UiIsolationMode::Classic4x3ZeroOverscan);
    CHECK(corner_direct.inside);
    CHECK(corner_direct.logical.x == doctest::Approx(0.0f));
    CHECK(corner_direct.logical.y == doctest::Approx(0.0f));

    const LogicalHitCoord margin_hit =
        ScreenToLogical(Vec2{80.0f, 360.0f}, direct_plan, UiIsolationMode::Classic4x3ZeroOverscan);
    CHECK_FALSE(margin_hit.inside);

    // Round-trip LogicalToScreen -> ScreenToLogical is exact.
    const Vec2 logical_pt{240.0f, 180.0f};
    const Vec2 screen_pt = LogicalToScreen(logical_pt, iso_direct.active_rect, Vec2{320.0f, 240.0f});
    const LogicalHitCoord roundtrip =
        ScreenToLogical(screen_pt, offscreen_plan, UiIsolationMode::Classic4x3ZeroOverscan);
    CHECK(roundtrip.inside);
    CHECK(roundtrip.logical.x == doctest::Approx(logical_pt.x));
    CHECK(roundtrip.logical.y == doctest::Approx(logical_pt.y));
}

TEST_CASE("visual_fx: all 25 animated combat motifs, 3 local lights, and 6 shadow casters wire into Scene") {
    VisualFxSystem fx;
    fx.SetViewportSize(320.0f, 240.0f);
    WeatherParticlePool pool;
    pool.Seed(99u);

    const VisualViewportCoord origin = fx.MapScreen(90.0f, 140.0f);
    const VisualViewportCoord anchor = fx.MapScreen(210.0f, 110.0f);

    // Exercise all 25 combat motifs and verify each emits animated particles with distinct names.
    for (u8 i = 0u; i < kCombatMotifCount; ++i) {
        const auto id = static_cast<CombatMotifId>(i);
        CHECK_FALSE(CombatMotifName(id).empty());
        pool.Clear();
        const VisualMotifDesc motif = MakeCombatMotif(id, CombatMotifParams{
                                                              .anchor = anchor,
                                                              .origin = origin,
                                                              .level = 2,
                                                              .intensity = 1.0f,
                                                              .pigment_hint = static_cast<u8>(i % 4u),
                                                              .has_trajectory = true,
                                                          });
        CHECK(motif.kind == VisualMotifKind::CombatProcedural);
        CHECK(motif.primary.animated_lifetime);
        CHECK(motif.emit_primary);
        CHECK(motif.emit_secondary);
        const VisualDispatchResult res = fx.Dispatch(motif, pool);
        CHECK(res.emitted_particles > 0u);
    }

    // Submit 3 local lights + 6 pose-following shadow casters + active weather particles into Scene::AppendFxGeometry.
    fx.Reset();
    pool.Clear();
    for (u32 i = 0u; i < kMaxLocalLightSlots; ++i) {
        CHECK(fx.SubmitLocalLight(LocalLightSlot{.position = Vec3{40.0f * static_cast<f32>(i + 1u), 100.0f, 0.0f},
                                                 .radius = 48.0f,
                                                 .linear_color = Vec3{1.0f, 0.7f, 0.3f},
                                                 .intensity = 0.25f + 0.1f * static_cast<f32>(i),
                                                 .source_id = i + 1u,
                                                 .active = true}));
    }
    for (u32 i = 0u; i < kMaxShadowCasterSlots; ++i) {
        CHECK(fx.SubmitShadowCaster(ShadowCasterDesc{.anchor_pos = Vec3{30.0f * static_cast<f32>(i + 1u), 120.0f, 0.0f},
                                                     .foot_pos = Vec3{30.0f * static_cast<f32>(i + 1u), 128.0f, 0.0f},
                                                     .radius = 12.0f,
                                                     .opacity = 0.8f,
                                                     .entity_id = 100u + i,
                                                     .active = true}));
    }
    CHECK(fx.ActiveLocalLightCount() == kMaxLocalLightSlots);
    CHECK(fx.ActiveShadowCasterCount() == kMaxShadowCasterSlots);

    (void)fx.Dispatch(MakeCombatMotif(CombatMotifId::ThunderStrike, CombatMotifParams{.anchor = anchor}), pool);
    pool.Step(0.05f, WeatherPreset::Clear);

    Scene scene;
    scene.AppendFxGeometry(fx, pool, UVec2{320u, 240u});
    CHECK(scene.local_lights.count == kSceneMaxLocalLights);
    CHECK(scene.quad_vertices.size() >= kMaxShadowCasterSlots * core::kQuadVertexCount);
    CHECK_FALSE(scene.batches.empty());
}

TEST_CASE("interpolation: translucent scrolling-UV surface wrap continuity and skip_motion_interp opt-out") {
    // Translucent scrolling-UV waterfall wrapping across the 1.0 -> 0.0 seam interpolates smoothly forward.
    const ScrollingSurfaceState prev_uv{
        .position = Vec3{0.0f, 0.0f, 0.0f},
        .uv_offset = Vec2{0.90f, 0.20f},
        .alpha = 0.60f,
        .cut_epoch = 1u,
        .translucent = true,
        .skip_motion_interp = false,
    };
    const ScrollingSurfaceState curr_uv{
        .position = Vec3{2.0f, 0.0f, 0.0f},
        .uv_offset = Vec2{0.10f, 0.40f},
        .alpha = 0.80f,
        .cut_epoch = 1u,
        .translucent = true,
        .skip_motion_interp = false,
    };
    const ScrollingSurfaceState mid_uv = InterpolateScrollingSurface(prev_uv, curr_uv, false, 0.5f);
    CHECK(mid_uv.position.x == doctest::Approx(1.0f));
    CHECK(mid_uv.uv_offset.x == doctest::Approx(0.0f).epsilon(1e-4f));
    CHECK(mid_uv.uv_offset.y == doctest::Approx(0.30f));
    CHECK(mid_uv.alpha == doctest::Approx(0.70f));

    // Explicit skip_motion_interp snaps directly to curr without blending position or UVs.
    ScrollingSurfaceState opt_out_uv = curr_uv;
    opt_out_uv.skip_motion_interp = true;
    const ScrollingSurfaceState snapped_uv = InterpolateScrollingSurface(prev_uv, opt_out_uv, false, 0.25f);
    CHECK(snapped_uv.position.x == doctest::Approx(2.0f));
    CHECK(snapped_uv.uv_offset.x == doctest::Approx(0.10f));
    CHECK(snapped_uv.uv_offset.y == doctest::Approx(0.40f));

    // SpriteCelState and PoseTrack honor skip_motion_interp persistently (without clearing the opt-out flag).
    const SpriteCelState sp_prev{Vec3{0.0f, 0.0f, 0.0f}, Vec2{1.0f, 1.0f}, 1u, false, false, 1u, false};
    const SpriteCelState sp_curr{Vec3{10.0f, 0.0f, 0.0f}, Vec2{2.0f, 2.0f}, 2u, true, false, 1u, true};
    const SpriteCelState sp_snapped = InterpolateSpriteCel(sp_prev, sp_curr, false, 0.25f);
    CHECK(sp_snapped.position.x == doctest::Approx(10.0f));
    CHECK(sp_snapped.cel_index == 2u);
    CHECK(sp_snapped.skip_motion_interp);

    std::array<PoseTrack, 1> tracks{PoseTrack{
        .id = 7u,
        .prev = TransformPose{Vec3{0.0f, 0.0f, 0.0f}},
        .curr = TransformPose{Vec3{20.0f, 0.0f, 0.0f}},
        .teleported = false,
        .skip_motion_interp = true,
    }};
    std::array<PresentedPose, 1> out_poses{};
    const auto presented = PresentInterpolated(tracks, 0.5, out_poses, true);
    REQUIRE(presented.size() == 1u);
    CHECK(presented[0].pose.position.x == doctest::Approx(20.0f));
    CHECK(tracks[0].skip_motion_interp);
}

TEST_CASE("scene: static-triangle dirty generation bit skips redundant hashing while preserving texture validation") {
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

    // Frame 1 hashes & builds static cache.
    REQUIRE(scene.Geometry(frame, textures));
    CHECK(scene.static_vb_dirty);
    CHECK(scene.static_hash_skips == 0u);

    // Frame 2 with clean generation bit skips 120 B/tri hashing.
    REQUIRE(scene.Geometry(frame, textures));
    CHECK_FALSE(scene.static_vb_dirty);
    CHECK(scene.static_hash_skips == 1u);

    // Out-of-bounds texture index MUST still be rejected on fast path!
    RenderFrameOutput bad_frame = frame;
    bad_frame.triangles[0].texture = 99u;
    CHECK_FALSE(scene.Geometry(bad_frame, textures));

    // Replacing texture handle generation invalidates fast path and rebuilds static batch handle.
    textures[0].handle = TextureHandle{kFirstTextureSlot, 2u};
    REQUIRE(scene.Geometry(frame, textures));
    CHECK(scene.static_vb_dirty);
    CHECK(scene.static_batches[0].image == textures[0].handle);
}

} // namespace

namespace visual_fx_test_section {
namespace visual_fx_test_section {

namespace {

using namespace client;
using namespace core;

TEST_CASE("visual_fx_test: zero_alloc_steady_state_step_and_fill") {
    static_assert(std::is_trivially_destructible_v<WeatherParticlePool>);
    static_assert(std::is_trivially_destructible_v<VisualFxSystem>);

    WeatherParticlePool pool;
    pool.Seed(1337u);
    VisualFxSystem fx;
    fx.SetViewportSize(426.0f, 240.0f);

    std::array<WeatherParticleVertex, kMaxWeatherParticles * kVerticesPerWeatherParticle> verts{};
    std::array<ParticleLight, kMaxWeatherParticleLights> lights{};

    static_assert(noexcept(pool.Step(0.016f, WeatherPreset::Embers)));
    static_assert(noexcept(pool.Emit(ParticleEmitParams{})));
    static_assert(noexcept(pool.FillParticleVertices(verts, 426.0f, 240.0f)));
    static_assert(noexcept(pool.FillParticleLights(lights, 426.0f)));
    static_assert(noexcept(fx.Step(0.016f)));
    static_assert(noexcept(fx.Dispatch(VisualMotifDesc{}, pool)));

    usize total_verts = 0u;
    usize total_lights = 0u;
    const VisualViewportCoord anchor = fx.MapScreen(160.0f, 120.0f);
    for (u32 frame = 0u; frame < 120u; ++frame) {
        if ((frame % 15u) == 0u) {
            VisualMotifDesc motif = MakeActiveSpellStreamMotif(anchor, kElementBitFire, 2, true);
            motif.luminance = VisualLuminanceTier::ElementalGlow;
            motif.use_preset_impulse = true;
            motif.impulse_preset = LightImpulsePreset::Fire;
            motif.preset_impulse_scale = 0.8f;
            motif.trigger_wave = true;
            motif.wave = ImpactPulseDesc{
                .screen_x = 160.0f,
                .screen_y = 120.0f,
                .intensity = 0.30f,
                .radius = 54.0f,
                .duration_sec = 0.24f,
                .color_rgb = 0xFF8833u,
                .shockwave = true,
            };
            (void)fx.Dispatch(motif, pool);
        }
        pool.Step(1.0f / 60.0f, WeatherPreset::Embers, 1.0f);
        fx.Step(1.0f / 60.0f);
        CHECK(pool.ActiveCount() <= kMaxWeatherParticles);

        const usize vcount = pool.FillParticleVertices(verts, 426.0f, 240.0f);
        CHECK((vcount % kVerticesPerWeatherParticle) == 0u);
        total_verts += vcount;

        const usize lcount = pool.FillParticleLights(lights, 426.0f);
        CHECK(lcount <= kMaxWeatherParticleLights);
        total_lights += lcount;
    }
    CHECK(total_verts > 0u);
    CHECK(total_lights > 0u);
}

TEST_CASE("visual_fx_test: depth_ordered_layers_and_brightest_lights") {
    WeatherParticlePool pool;
    pool.Seed(42u);

    // Emit foreground first, then background; FillParticleVertices must output Effect before EffectFront.
    CHECK(pool.Emit(ParticleEmitParams{
              .kind = ParticleKind::StarGlimmer,
              .layer = ParticleLayer::EffectFront,
              .count = 2u,
              .origin_x = 0.5f,
              .origin_y = 0.5f,
              .speed = 0.01f,
              .life_sec = 2.0f,
              .emissive = 0.95f,
              .color_rgb = 0xFFE888u,
          }) == 2u);
    CHECK(pool.Emit(ParticleEmitParams{
              .kind = ParticleKind::Ember,
              .layer = ParticleLayer::Effect,
              .count = 3u,
              .origin_x = 0.4f,
              .origin_y = 0.6f,
              .speed = 0.01f,
              .life_sec = 2.0f,
              .emissive = 0.55f,
              .color_rgb = 0xFF6622u,
          }) == 3u);

    pool.Step(0.25f, WeatherPreset::Clear);

    std::array<WeatherParticleVertex, 32u> verts{};
    const usize vcount = pool.FillParticleVertices(verts, 320.0f, 240.0f);
    REQUIRE(vcount == 5u * kVerticesPerWeatherParticle);

    // First 3 quads must be Ember (Effect), last 2 quads must be StarGlimmer (EffectFront).
    for (usize q = 0u; q < 3u; ++q) {
        CHECK(verts[q * kVerticesPerWeatherParticle].kind == doctest::Approx(static_cast<f32>(ParticleKind::Ember)));
    }
    for (usize q = 3u; q < 5u; ++q) {
        CHECK(verts[q * kVerticesPerWeatherParticle].kind ==
              doctest::Approx(static_cast<f32>(ParticleKind::StarGlimmer)));
    }

    // Emit 16 emissive sparks with varying emissive strengths and verify top 8 are sorted descending.
    pool.Clear();
    for (u32 i = 0u; i < 16u; ++i) {
        CHECK(pool.Emit(ParticleEmitParams{
                  .kind = ParticleKind::Ember,
                  .layer = ParticleLayer::Effect,
                  .count = 1u,
                  .origin_x = 0.5f,
                  .origin_y = 0.5f,
                  .speed = 0.0f,
                  .life_sec = 2.0f,
                  .emissive = 0.4f + (static_cast<f32>(i) * 0.1f),
                  .color_rgb = 0xFFAA44u,
              }) == 1u);
    }
    pool.Step(0.3f, WeatherPreset::Clear);
    std::array<ParticleLight, 16u> lights{};
    const usize lcount = pool.FillParticleLights(lights, 320.0f);
    REQUIRE(lcount == kMaxWeatherParticleLights);
    for (usize i = 1u; i < lcount; ++i) {
        CHECK(lights[i - 1u].intensity >= lights[i].intensity);
    }
}

TEST_CASE("visual_fx_test: in_view_culling_and_vanilla_disabled_early_out") {
    WeatherParticlePool pool;
    pool.Seed(7u);
    VisualFxSystem fx;

    const VisualViewportCoord offscreen = fx.MapScreen(-120.0f, 120.0f);
    CHECK_FALSE(offscreen.in_view);

    VisualMotifDesc offscreen_motif =
        MakeMicroPresenceMotif(offscreen, MicroPresenceSpec{.kind = ParticleKind::HolyMote,
                                                            .count = 4u,
                                                            .spread_x = 0.04f,
                                                            .spread_y = 0.04f,
                                                            .speed = 0.1f,
                                                            .size = 1.0f,
                                                            .life_sec = 0.6f,
                                                            .emissive = 0.8f,
                                                            .color_rgb = 0xFFFFFFu});
    offscreen_motif.luminance = VisualLuminanceTier::ElementalGlow;
    offscreen_motif.custom_impulse_peak = 0.2f;
    offscreen_motif.trigger_wave = true;
    offscreen_motif.wave = ImpactPulseDesc{.intensity = 0.3f, .duration_sec = 0.25f};

    const VisualDispatchResult culled = fx.Dispatch(offscreen_motif, pool);
    CHECK(culled.emitted_particles == 0u);
    CHECK(culled.impulse_id == 0u);
    CHECK_FALSE(culled.wave_triggered);
    CHECK(pool.ActiveCount() == 0u);
    CHECK(fx.ActiveImpactPulseCount() == 0u);

    // Enable vanilla_disabled -> early-out even for in-view motifs.
    const VisualViewportCoord onscreen = fx.MapScreen(160.0f, 120.0f);
    CHECK(onscreen.in_view);
    VisualMotifDesc onscreen_motif =
        MakePillarAndGlimmerMotif(onscreen, PillarMotifSpec{.pigment = {0xFFE890u, 0xFF8833u},
                                                            .beam_count = 3u,
                                                            .glimmer_count = 4u,
                                                            .beam_alpha = 0.4f,
                                                            .emissive = 0.8f});
    onscreen_motif.luminance = VisualLuminanceTier::RadiantUltimate;
    onscreen_motif.custom_impulse_peak = 0.2f;
    onscreen_motif.trigger_wave = true;
    onscreen_motif.wave = ImpactPulseDesc{.intensity = 0.35f, .duration_sec = 0.3f};

    fx.SetPolicy(VisualFxPolicy{.vanilla_disabled = true});
    const VisualDispatchResult disabled = fx.Dispatch(onscreen_motif, pool);
    CHECK(disabled.emitted_particles == 0u);
    CHECK(disabled.impulse_id == 0u);
    CHECK_FALSE(disabled.wave_triggered);
    CHECK_FALSE(fx.TriggerImpactPulse(onscreen_motif.wave));

    // Re-enable -> motif dispatches particles, local light impulse, and impact wave.
    fx.SetPolicy(VisualFxPolicy{.vanilla_disabled = false});
    const VisualDispatchResult active = fx.Dispatch(onscreen_motif, pool);
    CHECK(active.emitted_particles == 7u);
    CHECK(active.impulse_id > 0u);
    CHECK(active.wave_triggered);
    CHECK(fx.ActiveLocalLightCount() == 1u);
    CHECK(fx.ActiveImpactPulseCount() == 1u);
}

TEST_CASE("visual_fx_test: impact_pulse_4_slot_ring_attack_decay_and_eviction") {
    // Envelope attack (0.028s) and quadratic decay (pow=2.0).
    CHECK(EvaluateImpactPulseEnvelope(0.0f, 0.228f) == doctest::Approx(0.0f));
    CHECK(EvaluateImpactPulseEnvelope(kImpactPulseAttackSec * 0.5f, 0.228f) == doctest::Approx(0.5f));
    CHECK(EvaluateImpactPulseEnvelope(kImpactPulseAttackSec, 0.228f) == doctest::Approx(1.0f));
    // Halfway through 0.200s decay span -> (0.5)^2 = 0.25.
    CHECK(EvaluateImpactPulseEnvelope(kImpactPulseAttackSec + 0.100f, 0.228f) == doctest::Approx(0.25f));
    CHECK(EvaluateImpactPulseEnvelope(0.228f, 0.228f) == doctest::Approx(0.0f));

    VisualFxSystem fx;
    // Fill all 4 ring slots, step slightly so slot 0 has highest progress.
    CHECK(fx.TriggerImpactPulse(ImpactPulseDesc{.intensity = 0.20f, .duration_sec = 0.20f, .color_rgb = 0x111111u}));
    fx.Step(0.05f);
    CHECK(fx.TriggerImpactPulse(ImpactPulseDesc{.intensity = 0.30f, .duration_sec = 0.40f, .color_rgb = 0x222222u}));
    CHECK(fx.TriggerImpactPulse(ImpactPulseDesc{.intensity = 0.35f, .duration_sec = 0.40f, .color_rgb = 0x333333u}));
    CHECK(fx.TriggerImpactPulse(ImpactPulseDesc{.intensity = 0.40f, .duration_sec = 0.40f, .color_rgb = 0x444444u}));
    CHECK(fx.ActiveImpactPulseCount() == kImpactPulseSlotCount);

    // 5th pulse evicts the most-progressed slot (slot 0: 0x111111).
    CHECK(fx.TriggerImpactPulse(ImpactPulseDesc{.intensity = 0.50f, .duration_sec = 0.228f, .color_rgb = 0x555555u}));
    CHECK(fx.ActiveImpactPulseCount() == kImpactPulseSlotCount);
    CHECK(fx.ImpactPulses()[0].color_rgb == 0x555555u);

    // Step to attack peak (0.028s) and verify peak query picks slot 0 at full intensity.
    fx.Step(kImpactPulseAttackSec);
    ImpactPulse peak{};
    REQUIRE(fx.QueryPeakImpactPulse(peak));
    CHECK(peak.color_rgb == 0x555555u);
    CHECK(peak.current_intensity == doctest::Approx(0.50f).epsilon(1e-3f));

    // Step halfway through decay of slot 0 -> current_intensity = 0.50 * 0.25 = 0.125.
    fx.Step(0.100f);
    CHECK(fx.ImpactPulses()[0].current_intensity == doctest::Approx(0.125f).epsilon(1e-3f));

    // Step past all durations -> ring drains to 0.
    fx.Step(1.0f);
    CHECK(fx.ActiveImpactPulseCount() == 0u);
    CHECK_FALSE(fx.QueryPeakImpactPulse(peak));
}

TEST_CASE("visual_fx_test: oklab_blue_channel_sign_and_endpoint_accuracy") {
    // Pure sRGB primaries & white/black round-trip cleanly.
    // Crucially, pure green (0, 1, 0) fails catastrophically if LmsToLinear blue M sign is +0.7034 instead of -0.7034.
    const std::array<Vec3, 6u> primaries = {{
        Vec3{0.0f, 0.0f, 0.0f},
        Vec3{1.0f, 1.0f, 1.0f},
        Vec3{1.0f, 0.0f, 0.0f},
        Vec3{0.0f, 1.0f, 0.0f},
        Vec3{0.0f, 0.0f, 1.0f},
        Vec3{0.25f, 0.65f, 0.90f},
    }};
    for (const Vec3& c : primaries) {
        const Vec3 roundtrip = OklabToSrgb(SrgbToOklab(c));
        CHECK(roundtrip.x == doctest::Approx(c.x).epsilon(1e-4f));
        CHECK(roundtrip.y == doctest::Approx(c.y).epsilon(1e-4f));
        CHECK(roundtrip.z == doctest::Approx(c.z).epsilon(1e-4f));
    }

    // Pure green specifically must have near-zero linear blue (no spurious cyan contamination).
    const Vec3 green_linear = OklabToLinearRgb(LinearRgbToOklab(Vec3{0.0f, 1.0f, 0.0f}));
    CHECK(green_linear.x == doctest::Approx(0.0f).epsilon(1e-4f));
    CHECK(green_linear.y == doctest::Approx(1.0f).epsilon(1e-4f));
    CHECK(green_linear.z == doctest::Approx(0.0f).epsilon(1e-4f));

    // Signed cbrt preservation for out-of-gamut negative linear RGB / LMS coordinates.
    const Vec3 neg_linear{-0.15f, 0.50f, -0.25f};
    const OklabTriplet neg_lab = LinearRgbToOklab(neg_linear);
    CHECK(std::isfinite(neg_lab.l));
    CHECK(std::isfinite(neg_lab.a));
    CHECK(std::isfinite(neg_lab.b));
    const Vec3 neg_roundtrip = OklabToLinearRgb(neg_lab);
    CHECK(neg_roundtrip.x == doctest::Approx(neg_linear.x).epsilon(1e-4f));
    CHECK(neg_roundtrip.y == doctest::Approx(neg_linear.y).epsilon(1e-4f));
    CHECK(neg_roundtrip.z == doctest::Approx(neg_linear.z).epsilon(1e-4f));

    // Endpoint accuracy of LerpOklabSrgb / LerpOklabRgb24.
    const Vec3 warm{1.0f, 0.55f, 0.15f};
    const Vec3 cool{0.20f, 0.60f, 0.95f};
    const Vec3 at0 = LerpOklabSrgb(warm, cool, 0.0f);
    const Vec3 at1 = LerpOklabSrgb(warm, cool, 1.0f);
    CHECK(at0.x == doctest::Approx(warm.x).epsilon(1e-4f));
    CHECK(at0.y == doctest::Approx(warm.y).epsilon(1e-4f));
    CHECK(at0.z == doctest::Approx(warm.z).epsilon(1e-4f));
    CHECK(at1.x == doctest::Approx(cool.x).epsilon(1e-4f));
    CHECK(at1.y == doctest::Approx(cool.y).epsilon(1e-4f));
    CHECK(at1.z == doctest::Approx(cool.z).epsilon(1e-4f));

    CHECK(LerpOklabRgb24(0xFFE07Au, 0x389CF0u, 0.0f) == 0xFFE07Au);
    CHECK(LerpOklabRgb24(0xFFE07Au, 0x389CF0u, 1.0f) == 0x389CF0u);
}

TEST_CASE("visual_fx_test: elemental_signatures_aura_tiers_and_shadow_casters") {
    CHECK(ResolveElementalSignature(kElementBitFire).element == ElementKind::Fire);
    CHECK(ResolveElementalSignature(kElementBitIce).element == ElementKind::Ice);
    CHECK(ResolveElementalSignature(kElementBitThunder).element == ElementKind::Thunder);
    CHECK(ResolveElementalSignature(kElementBitWind).element == ElementKind::Wind);
    CHECK(ResolveElementalSignature(kElementBitHoly).element == ElementKind::Holy);
    CHECK(ResolveElementalSignature(kElementBitEarth).element == ElementKind::Earth);
    CHECK(ResolveElementalSignature(kElementBitArcane).element == ElementKind::Arcane);

    // Aura priority order: Transform(5) > Ward(4) > Stance(3) > StatBuff(2) > Ailment(1).
    const ActorAuraSignature transform = ResolveActorAuraSignature(
        ActorAuraInput{.aura_flags = kAuraFlagActive | kAuraFlagTransform | kAuraFlagWard, .form_or_stat_hint = 4u});
    CHECK(transform.active);
    CHECK(transform.tier == AuraTier::Transform);
    CHECK(transform.priority == 5);

    const ActorAuraSignature ward =
        ResolveActorAuraSignature(ActorAuraInput{.aura_flags = kAuraFlagActive | kAuraFlagWard | kAuraFlagStatBuff});
    CHECK(ward.tier == AuraTier::Ward);
    CHECK(ward.priority == 4);

    const ActorAuraSignature stance = ResolveActorAuraSignature(
        ActorAuraInput{.aura_flags = kAuraFlagActive | kAuraFlagStance, .stance_focused = true});
    CHECK(stance.tier == AuraTier::Stance);
    CHECK(stance.priority == 3);

    const ActorAuraSignature buff = ResolveActorAuraSignature(
        ActorAuraInput{.aura_flags = kAuraFlagActive | kAuraFlagStatBuff, .form_or_stat_hint = 2u});
    CHECK(buff.tier == AuraTier::StatBuff);
    CHECK(buff.priority == 2);

    const ActorAuraSignature ailment =
        ResolveActorAuraSignature(ActorAuraInput{.aura_flags = kAuraFlagActive | kAuraFlagPoisoned});
    CHECK(ailment.tier == AuraTier::Ailment);
    CHECK(ailment.priority == 1);

    // Local light 3-slot cap keeps the 3 brightest lights, and pose-following shadow caster updates in place.
    VisualFxSystem fx;
    CHECK(fx.SubmitLocalLight(LocalLightSlot{.radius = 30.0f, .intensity = 0.2f, .source_id = 1u, .active = true}));
    CHECK(fx.SubmitLocalLight(LocalLightSlot{.radius = 30.0f, .intensity = 0.5f, .source_id = 2u, .active = true}));
    CHECK(fx.SubmitLocalLight(LocalLightSlot{.radius = 30.0f, .intensity = 0.3f, .source_id = 3u, .active = true}));
    CHECK(fx.SubmitLocalLight(LocalLightSlot{.radius = 30.0f, .intensity = 0.9f, .source_id = 4u, .active = true}));
    CHECK(fx.ActiveLocalLightCount() == kMaxLocalLightSlots);
    bool has_weakest = false;
    bool has_strongest = false;
    for (const LocalLightSlot& s : fx.LocalLights()) {
        if (s.source_id == 1u) has_weakest = true;
        if (s.source_id == 4u) has_strongest = true;
    }
    CHECK_FALSE(has_weakest);
    CHECK(has_strongest);

    CHECK(fx.SubmitShadowCaster(ShadowCasterDesc{.anchor_pos = Vec3{10.0f, 20.0f, 0.0f},
                                                 .foot_pos = Vec3{10.0f, 22.0f, 0.0f},
                                                 .radius = 8.0f,
                                                 .entity_id = 77u,
                                                 .active = true}));
    CHECK(fx.SubmitShadowCaster(ShadowCasterDesc{.anchor_pos = Vec3{15.0f, 25.0f, 0.0f},
                                                 .foot_pos = Vec3{15.0f, 27.0f, 0.0f},
                                                 .radius = 8.0f,
                                                 .entity_id = 77u,
                                                 .active = true}));
    CHECK(fx.ActiveShadowCasterCount() == 1u);
    CHECK(fx.ShadowCasters()[0].foot_pos.x == doctest::Approx(15.0f));
}

TEST_CASE("visual_fx_test: weather_presets_toml_parsing") {
    constexpr StrView kToml = R"toml(
schema = 1

[weather]
preset = "Rain"
intensity = 1.25
wind_x = -0.15
wind_y = 0.05
tint = 0x88CCFF
light_gain = 1.5

[area.12]
preset = "Blizzard"
intensity = 1.8
wind_x = -0.45
tint_rgb = 0xDDEEFF

[area.42]
preset = "crystal"
intensity = 0.9
light_gain = 2.0
)toml";

    WeatherPresetTable table{};
    REQUIRE(ParseWeatherPresetsToml(kToml, table));
    CHECK(table.schema == 1u);
    CHECK(table.global.preset == WeatherPreset::Rain);
    CHECK(table.global.intensity == doctest::Approx(1.25f));
    CHECK(table.global.wind_x == doctest::Approx(-0.15f));
    CHECK(table.global.wind_y == doctest::Approx(0.05f));
    CHECK(table.global.tint_rgb == 0x88CCFFu);
    CHECK(table.global.light_gain == doctest::Approx(1.5f));
    CHECK(table.global.enabled);

    REQUIRE(table.area_overrides[12].has_value());
    CHECK(table.area_overrides[12]->preset == WeatherPreset::Blizzard);
    CHECK(table.area_overrides[12]->intensity == doctest::Approx(1.8f));
    CHECK(table.area_overrides[12]->tint_rgb == 0xDDEEFFu);

    REQUIRE(table.area_overrides[42].has_value());
    CHECK(table.area_overrides[42]->preset == WeatherPreset::Crystal);
    CHECK(table.area_overrides[42]->light_gain == doctest::Approx(2.0f));
    CHECK_FALSE(table.area_overrides[7].has_value());

    // Invalid schema version is rejected.
    WeatherPresetTable bad_table{};
    CHECK_FALSE(ParseWeatherPresetsToml("schema = 2\n[weather]\npreset = \"rain\"\n", bad_table));
    CHECK_FALSE(ParseWeatherPresetsToml("not valid = [toml", bad_table));

    // All 11 WeatherPresets and 28 ParticleKinds round-trip through Name <-> Find.
    for (u8 p = 0u; p < kWeatherPresetCount; ++p) {
        const auto preset = static_cast<WeatherPreset>(p);
        const Opt<WeatherPreset> found = FindWeatherPreset(WeatherPresetName(preset));
        REQUIRE(found.has_value());
        CHECK(*found == preset);
    }
    for (u8 k = 0u; k < kParticleKindCount; ++k) {
        const auto kind = static_cast<ParticleKind>(k);
        const Opt<ParticleKind> found = FindParticleKind(ParticleKindName(kind));
        REQUIRE(found.has_value());
        CHECK(*found == kind);
    }
}

} // namespace

} // namespace visual_fx_test_section

namespace shader_library_test_section {

namespace {

using namespace client;
using namespace core;

namespace fs = std::filesystem;

[[nodiscard]] std::vector<byte> ToBytes(StrView text) {
    return std::vector<byte>{reinterpret_cast<const byte*>(text.data()),
                             reinterpret_cast<const byte*>(text.data() + text.size())};
}

void WriteTextFile(const fs::path& target, StrView content) {
    std::error_code ec;
    fs::create_directories(target.parent_path(), ec);
    std::ofstream out(target, std::ios::binary);
    REQUIRE(out.good());
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

} // namespace

TEST_CASE("shader_library embeds all built-in shader modules") {
    CHECK(EmbeddedShaderCount() >= 14u);
    CHECK(FindEmbeddedShader("common/scene_header.glsl").has_value());
    CHECK(FindEmbeddedShader("scene/scene.vert").has_value());
    CHECK(FindEmbeddedShader("scene/world.vert").has_value());
    CHECK(FindEmbeddedShader("post/present_crt.frag").has_value());
    CHECK(FindEmbeddedShader("ui/overlay.frag").has_value());
    CHECK_FALSE(FindEmbeddedShader("missing/nope.frag").has_value());
}

TEST_CASE("shader_library honors dev > vfs > embedded override precedence") {
    const StrView key = "scene/scene.frag";
    const StrView embedded = FindEmbeddedShader(key).value_or(StrView{});
    REQUIRE(!embedded.empty());

    const auto mount = io::MakeMemoryMount({io::NamedBytes{"shaders/scene/scene.frag", ToBytes("// vfs override\n")}});
    REQUIRE(mount.has_value());
    io::Vfs vfs;
    vfs.Add(*mount);

    ShaderResolveResult resolved{};
    CHECK(ResolveShaderSource(ShaderResolveRequest{key, {}, nullptr, embedded}, resolved));
    CHECK_FALSE(resolved.overridden);
    CHECK(resolved.source == embedded);

    CHECK(ResolveShaderSource(ShaderResolveRequest{key, {}, &vfs, embedded}, resolved));
    CHECK(resolved.overridden);
    CHECK(resolved.path == "shaders/scene/scene.frag");
    CHECK(resolved.source == "// vfs override\n");

    const fixtures::TemporaryDirectory tmp;
    WriteTextFile(tmp.Path() / key, "// dev override\n");
    const Str dev_dir = core::PathToUtf8(tmp.Path());

    CHECK(ResolveShaderSource(ShaderResolveRequest{key, dev_dir, &vfs, embedded}, resolved));
    CHECK(resolved.overridden);
    CHECK(resolved.source == "// dev override\n");

    CHECK(ResolveShaderSource(ShaderResolveRequest{"post/present_linear.frag", dev_dir, &vfs, embedded}, resolved));
    CHECK_FALSE(resolved.overridden);
    CHECK(resolved.source == embedded);
}

} // namespace shader_library_test_section

TEST_CASE("world_lighting: unifies weather, GI, PBR, water, local lights, and light-reactive character shadows") {
    sim::SceneEnvironment env{};
    env.sun_direction = Vec3{0.8f, 0.5f, 0.2f};
    env.sun_color = Vec4{1.0f, 0.96f, 0.88f, 1.0f};
    env.ambient_color = Vec4{0.45f, 0.50f, 0.58f, 1.0f};
    env.hd_lighting = true;

    const Hd2dPostConfig balanced = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    const Hd2dPostConfig classic = MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp);

    // ClassicCrisp disables modernization effects when hd_lighting is off.
    sim::SceneEnvironment classic_env = env;
    classic_env.hd_lighting = false;
    classic_env.weather_kind = static_cast<u8>(WeatherPreset::Storm);
    classic_env.weather_intensity = 1.0f;
    const WeatherAtmosphere classic_atmo = ResolveWeatherAtmosphere(classic_env, classic);
    CHECK(classic_atmo.wetness == doctest::Approx(0.0f));
    CHECK(classic_atmo.fog_density == doctest::Approx(0.0f));
    CHECK(classic_atmo.water_ripple_strength == doctest::Approx(0.0f));

    // Storm weather couples wetness, overcast attenuation, fog, and boosted water ripples.
    sim::SceneEnvironment storm_env = env;
    storm_env.weather_kind = static_cast<u8>(WeatherPreset::Storm);
    storm_env.weather_intensity = 1.0f;
    const WeatherAtmosphere clear_atmo = ResolveWeatherAtmosphere(env, balanced);
    const WeatherAtmosphere storm_atmo = ResolveWeatherAtmosphere(storm_env, balanced);
    CHECK(storm_atmo.wetness > 0.7f);
    CHECK(storm_atmo.overcast > 0.5f);
    CHECK(storm_atmo.fog_density > clear_atmo.fog_density);
    CHECK(storm_atmo.water_ripple_strength > clear_atmo.water_ripple_strength);

    // Clear sun from +X casts shadow toward -X; storm softens cast shadow while keeping contact AO.
    VisualFxSystem fx{};
    WeatherParticlePool pool{};
    const WorldLightingState clear_lit = BuildWorldLightingState(env, balanced, fx, pool, UVec2{320u, 240u}, 1.5f);
    const WorldLightingState storm_lit =
        BuildWorldLightingState(storm_env, balanced, fx, pool, UVec2{320u, 240u}, 1.5f);
    const CharacterShadowProjection sun_shadow = SolveCharacterShadow(Vec2{160.0f, 120.0f}, 12.0f, 28.0f, clear_lit);
    const CharacterShadowProjection storm_shadow = SolveCharacterShadow(Vec2{160.0f, 120.0f}, 12.0f, 28.0f, storm_lit);
    CHECK(sun_shadow.cast_dir_2d.x < -0.5f);
    CHECK(sun_shadow.cast_opacity > storm_shadow.cast_opacity);
    CHECK(storm_shadow.contact_opacity > 0.1f);

    // A strong local light placed to the left (-X) opposes the +X sun, steering shadow toward +X
    // and emitting a secondary cast shadow; UnifiedSceneHdUniforms packs all light/GI/water/fog data.
    REQUIRE(fx.SubmitLocalLight(LocalLightSlot{
        .position = Vec3{120.0f, 120.0f, 0.0f},
        .radius = 96.0f,
        .linear_color = Vec3{1.0f, 0.75f, 0.35f},
        .intensity = 2.0f,
        .source_id = 77u,
        .active = true,
    }));
    REQUIRE(fx.SubmitShadowCaster(ShadowCasterDesc{
        .anchor_pos = Vec3{160.0f, 108.0f, 0.0f},
        .foot_pos = Vec3{160.0f, 120.0f, 0.0f},
        .radius = 12.0f,
        .height = 28.0f,
        .opacity = 1.0f,
        .entity_id = 1u,
        .active = true,
    }));
    const WorldLightingState local_lit = BuildWorldLightingState(env, balanced, fx, pool, UVec2{320u, 240u}, 2.0f);
    CHECK(local_lit.local_light_count == 1u);
    const CharacterShadowProjection local_shadow = SolveCharacterShadow(Vec2{160.0f, 120.0f}, 12.0f, 28.0f, local_lit);
    CHECK(local_shadow.cast_dir_2d.x > 0.2f);
    CHECK(local_shadow.has_secondary);

    const UnifiedSceneHdUniforms uniforms = BuildUnifiedSceneHdUniforms(local_lit, true);
    CHECK(uniforms.ambient_hd.w == doctest::Approx(1.0f));
    CHECK(uniforms.sun_emissive.w > 1.0f);
    CHECK(uniforms.gi_sky_ground.w > 0.5f);
    CHECK(uniforms.local_pos_rad[0].w > 0.0f);
    CHECK(uniforms.local_col_int[0].w == doctest::Approx(2.0f));

    Scene scene;
    scene.AppendFxGeometry(fx, pool, UVec2{320u, 240u}, &local_lit);
    // Emits contact + primary cast + secondary cast = 3 shadow quads (12 vertices).
    CHECK(scene.quad_vertices.size() >= 12u);
}

} // namespace visual_fx_test_section
