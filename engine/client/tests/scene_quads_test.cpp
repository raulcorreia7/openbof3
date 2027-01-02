#include <engine/client/render/frame_pacer.hpp>
#include <engine/client/render/shader_contracts.hpp>
#include <engine/client/render/shader_library.hpp>
#include <engine/client/render/visual_fx.hpp>
#include <engine/client/render/weather_particles.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/math/color.hpp>
#include <engine/core/math/scalar.hpp>
#include <engine/core/quad_geometry.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/mount.hpp>
#include <engine/rhi/shader_compiler.hpp>

#include "../render/organic_aura.hpp"
#include "../render/renderer_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <type_traits>
#include <vector>

namespace {

using namespace client;
using namespace client::internal;
using namespace core;
using namespace sim;

constexpr f32 kQuarterAlpha = 0.25f;
constexpr u32 kLayerBg = 0u, kLayerStatic = 1u, kLayerOverlay = 2u;

bool SameVertex(const Vertex& a, const Vertex& b) noexcept {
    return a.position == b.position && a.texel == b.texel && a.color == b.color;
}

SceneCamera MakeCam(f32 dist = 10.0f, f32 near_p = 0.1f, f32 far_p = 100.0f, Vec3 tgt = {0, 0, 0}) noexcept {
    SceneCamera c{};
    c.active = true;
    c.target = tgt;
    c.distance = dist;
    c.focal_length = 1.6f;
    c.near_plane = near_p;
    c.far_plane = far_p;
    c.allow_widescreen = true;
    return c;
}

TEST_CASE("scene: quad capacity, indexed quad expansion, layers, fullscreen image, and static cache") {
    constexpr usize kLegacyCap = std::numeric_limits<u32>::max() / (kQuadTriangleIndexCount * sizeof(Vertex));
    static_assert(kMaxIndexedQuadCapacity > kLegacyCap);
    CHECK(Renderer::QuadCapacity() == kMaxIndexedQuadCapacity);

    // 4-vertex indexed quads + LoopCCW expansion + quarter additive alpha.
    Scene scene;
    CHECK(scene.Empty());
    RenderFrameOutput frame;
    const Vec4 c0{0.2f, 0.4f, 0.6f, 0.8f};
    const Vec4 c1{1.0f, 0.5f, 0.25f, 0.8f};
    frame.quads.push_back(
        {.x = 0.1f, .y = 0.2f, .w = 0.3f, .h = 0.4f, .rgba = c0, .layer = kLayerOverlay, .blend = BlendMode::Alpha});
    frame.quads.push_back({.x = 0.5f,
                           .y = 0.2f,
                           .w = 0.2f,
                           .h = 0.5f,
                           .rgba = c1,
                           .layer = kLayerOverlay,
                           .blend = BlendMode::QuarterAdditive});
    REQUIRE(scene.Geometry(frame, {}));
    REQUIRE((!scene.Empty() && scene.vertices.empty() && scene.static_vertices.empty() &&
             scene.quad_vertices.size() == 2u * kQuadVertexCount && scene.batches.size() == 2u &&
             scene.batches[0].indexed_quads && scene.batches[0].start == 0u &&
             scene.batches[0].count == kQuadVertexCount && scene.batches[1].indexed_quads &&
             scene.batches[1].start == kQuadVertexCount && scene.batches[1].count == kQuadVertexCount));

    std::array<u32, kQuadTriangleIndexCount> idx{};
    REQUIRE(FillQuadIndices<u32>(MutSpan<u32>{idx}, 1u, 0u, QuadOrder::LoopCCW) == idx.size());
    for (usize bi = 0u; bi < 2u; ++bi) {
        const usize base = scene.batches[bi].start;
        const std::array<Vertex, kQuadVertexCount> q{scene.quad_vertices[base], scene.quad_vertices[base + 1],
                                                     scene.quad_vertices[base + 2], scene.quad_vertices[base + 3]};
        const auto exp = QuadToTriangles(q, QuadOrder::LoopCCW);
        for (usize i = 0; i < kQuadTriangleIndexCount; ++i)
            CHECK(SameVertex(scene.quad_vertices[base + idx[i]], exp[i]));
        CHECK(q[0].color == (bi == 0u ? c0 : Vec4{c1.x, c1.y, c1.z, c1.w * kQuarterAlpha}));
    }

    // Dynamic triangles + quads on same layer stay separate and ordered.
    frame = {};
    frame.triangles.push_back({{0, 0}, {0.5f, 0}, {0, 0.5f}, Vec4{1}, kLayerBg});
    frame.quads.push_back({.x = 0.25f, .y = 0.25f, .w = 0.5f, .h = 0.5f, .rgba = Vec4{0.5f}, .layer = kLayerBg});
    frame.quads.push_back({.x = 0, .y = 0, .w = 0.1f, .h = 0.1f, .rgba = Vec4{0.25f}, .layer = kLayerBg});
    REQUIRE(scene.Geometry(frame, {}));
    SortSceneBatches(scene);
    CHECK((scene.vertices.size() == kTriangleVertexCount && scene.quad_vertices.size() == 2u * kQuadVertexCount &&
           scene.batches.size() == 2u && !scene.batches[0].indexed_quads &&
           scene.batches[0].count == kTriangleVertexCount && scene.batches[1].indexed_quads &&
           scene.batches[1].count == 2u * kQuadVertexCount));

    // Fullscreen image single triangle vs multi-image indexed quads.
    std::array<Texture, 2u> tex{};
    tex[0].handle = TextureHandle{1u, 1u};
    tex[1].handle = TextureHandle{2u, 1u};
    frame = {};
    frame.images.push_back({0, 0, 1, 1, 64u, 32u, {}, kLayerBg});
    REQUIRE(scene.Geometry(frame, Span<Texture>{tex}.first(1u)));
    CHECK((scene.vertices.size() == FullscreenTriangle().size() && scene.quad_vertices.empty() &&
           scene.batches.size() == 1u && scene.batches[0].present_image && !scene.batches[0].indexed_quads));

    frame = {};
    frame.images.push_back({0, 0, 0.5f, 0.5f, 64u, 32u, {}, kLayerBg});
    frame.images.push_back({0.5f, 0.5f, 0.5f, 0.5f, 64u, 32u, {}, kLayerBg});
    REQUIRE(scene.Geometry(frame, tex));
    CHECK((scene.vertices.empty() && scene.quad_vertices.size() == 2u * kQuadVertexCount &&
           scene.batches.size() == 2u && scene.batches[0].indexed_quads && !scene.batches[0].present_image &&
           scene.batches[1].indexed_quads && !scene.batches[1].present_image));

    // Static terrain cache isolation, dirty generation skip, OOB texture rejection, and handle gen invalidation.
    Scene st_scene;
    RenderFrameOutput sf;
    sf.images.push_back({0, 0, 0, 0, 64u, 32u, {}, kLayerBg});
    RenderTriangle tri{};
    tri.a = {0, 0};
    tri.b = {1, 0};
    tri.c = {0, 1};
    tri.rgba = Vec4{1};
    tri.layer = kLayerStatic;
    tri.texture = 1u;
    sf.triangles.push_back(tri);
    sf.quads.push_back({.x = 0.1f, .y = 0.1f, .w = 0.2f, .h = 0.2f, .rgba = Vec4{1}, .layer = kLayerStatic});
    REQUIRE(st_scene.Geometry(sf, Span<Texture>{tex}.first(1u)));
    CHECK((st_scene.static_vertices.size() == kTriangleVertexCount &&
           st_scene.quad_vertices.size() == kQuadVertexCount && st_scene.vertices.empty() &&
           st_scene.batches.size() == 2u && st_scene.batches[0].use_static_vb && !st_scene.batches[0].indexed_quads &&
           !st_scene.batches[1].use_static_vb && st_scene.batches[1].indexed_quads && st_scene.static_vb_dirty &&
           st_scene.static_hash_skips == 0u));

    REQUIRE(st_scene.Geometry(sf, Span<Texture>{tex}.first(1u)));
    CHECK((!st_scene.static_vb_dirty && st_scene.static_hash_skips == 1u));
    auto bad_sf = sf;
    bad_sf.triangles[0].texture = 99u;
    CHECK_FALSE(st_scene.Geometry(bad_sf, Span<Texture>{tex}.first(1u)));
    tex[0].handle = TextureHandle{1u, 2u};
    REQUIRE(st_scene.Geometry(sf, Span<Texture>{tex}.first(1u)));
    CHECK((st_scene.static_vb_dirty && st_scene.static_batches[0].image == tex[0].handle));
}

SceneTexture MakeSolidTexture(u64 id, u64 revision, byte fill, u32 extent = 2u) {
    SceneTexture texture{};
    texture.id = id;
    texture.width = texture.height = extent;
    texture.revision = revision;
    texture.rgba8.assign(static_cast<usize>(extent) * extent * 4u, fill);
    return texture;
}

void CheckWorldTextureLifetime() {
    rhi::Device dev;
    ankerl::unordered_dense::map<u64, WorldTextureSlot> cache;
    RenderFrameOutput frame;
    frame.textures = {MakeSolidTexture(10, 1, byte{0x11}), MakeSolidTexture(20, 1, byte{0x22})};
    REQUIRE(SyncWorldTextures(dev, cache, frame) == TextureSync::Uploaded);
    const auto h10 = cache[10].texture.handle;
    CHECK((cache.size() == 2u && dev.Valid(h10)));

    frame.textures = {MakeSolidTexture(20, 1, byte{0x22}), MakeSolidTexture(30, 1, byte{0x33})};
    REQUIRE(SyncWorldTextures(dev, cache, frame) == TextureSync::Uploaded);
    CHECK((cache.size() == 2u && !cache.contains(10) && !dev.Valid(h10) && cache.contains(30)));

    frame.textures = {MakeSolidTexture(10, 2, byte{0x44}), MakeSolidTexture(30, 1, byte{0x33})};
    REQUIRE(SyncWorldTextures(dev, cache, frame) == TextureSync::Uploaded);
    const auto h10_r = cache[10].texture.handle;
    CHECK((dev.Valid(h10_r) && cache[10].revision == 2u));

    frame.textures = {MakeSolidTexture(10, 3, byte{0x55}, 4u), MakeSolidTexture(30, 1, byte{0x33})};
    REQUIRE(SyncWorldTextures(dev, cache, frame) == TextureSync::Uploaded);
    CHECK((!dev.Valid(h10_r) && dev.Valid(cache[10].texture.handle) && cache[10].texture.size == UVec2{4u, 4u} &&
           cache[10].revision == 3u));
    frame.textures.clear();
    REQUIRE(SyncWorldTextures(dev, cache, frame) == TextureSync::Unchanged);
    CHECK(cache.empty());
}

void CheckCameraProjection() {
    const SceneCamera cam = MakeCam(8.0f, 0.5f, 100.5f, {2, 1, -3});
    const auto basis = BuildWorldCameraBasis(cam, {1280u, 720u});
    const auto u_id = BuildWorldCameraUniform(basis, {256, 128}, NormalizeModelTransform(std::array<f32, 16>{}));
    CHECK((u_id.eye_and_focal_x.x == doctest::Approx(2.0f) && u_id.eye_and_focal_x.y == doctest::Approx(1.0f) &&
           u_id.eye_and_focal_x.z == doctest::Approx(5.0f)));
    CHECK(u_id.eye_and_focal_x.w == doctest::Approx(basis.focal_x));
    CHECK(u_id.right_and_focal_y.w == doctest::Approx(basis.focal_y));
    CHECK(u_id.up_and_near.w == doctest::Approx(0.5f));
    CHECK(u_id.forward_and_far.w == doctest::Approx(100.5f));
    CHECK((u_id.uv_scale.x == doctest::Approx(256.0f) && u_id.uv_scale.y == doctest::Approx(128.0f)));
    for (const auto i : {0u, 5u, 10u, 15u}) CHECK(u_id.model[i] == doctest::Approx(1.0f));
    auto custom = u_id.model;
    custom[12] = 4.0f;
    CHECK(BuildWorldCameraUniform(basis, {1, 1}, NormalizeModelTransform(custom)).model[12] == doctest::Approx(4.0f));

    SceneMesh m{};
    m.blend = BlendMode::QuarterAdditive;
    m.vertices = {{{1, 2, 3}, {0.25f, 0.75f}, {0.8f, 0.6f, 0.4f, 1.0f}}};
    std::vector<Vertex> gv;
    FillRetainedMeshVertices(m, gv);
    REQUIRE((gv.size() == 1u && gv[0].position == Vec3{1, 2, 3} && gv[0].texel == Vec2{0.25f, 0.75f} &&
             gv[0].color.w == doctest::Approx(kQuarterAlpha)));

    Scene s;
    RenderFrameOutput f;
    f.camera = cam;
    SceneSprite sp{};
    sp.position = {2, 1, -3};
    sp.size = {1, 1};
    sp.pivot = {0.5f, 0.5f};
    f.world_sprites.push_back(sp);
    AppendWorldGeometry(s, f, {1280u, 720u}, {});
    const f32 exp_z = ((8.0f - cam.near_plane) * cam.far_plane) / ((cam.far_plane - cam.near_plane) * 8.0f);
    REQUIRE((s.vertices.size() == 6u && s.vertices[0].position.z == doctest::Approx(exp_z)));
}

TEST_CASE("world_scene: 3D projection, near-plane clipping, uniforms, depth, and texture sync") {
    const ankerl::unordered_dense::map<u64, WorldTextureSlot> empty_tex;

    // Widening the viewport narrows the projected mesh without changing its height.
    {
        Scene narrow;
        Scene wide;
        RenderFrameOutput f;
        f.camera = MakeCam(10.0f);
        SceneMesh m{};
        m.layer = 1u;
        m.vertices = {{{-1, 0, 0}, {0, 0}, {1, 1, 1, 1}},
                      {{1, 0, 0}, {1, 0}, {1, 1, 1, 1}},
                      {{0, 1, 0}, {0.5f, 1}, {1, 1, 1, 1}}};
        f.world_meshes.push_back(m);
        SceneSprite near_sp{};
        near_sp.position = {0, 0, 2};
        near_sp.size = {2, 2};
        near_sp.color = {1, 0, 0, 1};
        near_sp.layer = 2u;
        SceneSprite far_sp = near_sp;
        far_sp.position = {0, 0, -2};
        far_sp.color = {0, 0, 1, 1};
        f.world_sprites = {near_sp, far_sp};
        AppendWorldGeometry(wide, f, {2560u, 720u}, empty_tex);
        REQUIRE(wide.vertices.size() == 15u);
        CHECK((wide.vertices[3].color.z == doctest::Approx(1.0f) && wide.vertices[9].color.x == doctest::Approx(1.0f)));
        AppendWorldGeometry(narrow, f, {960u, 720u}, empty_tex);
        REQUIRE(narrow.vertices.size() >= 3u);
        CHECK(((wide.vertices[1].position.x - wide.vertices[0].position.x) <
                   (narrow.vertices[1].position.x - narrow.vertices[0].position.x) &&
               (wide.vertices[2].position.y - wide.vertices[0].position.y) ==
                   doctest::Approx(narrow.vertices[2].position.y - narrow.vertices[0].position.y)));
    }

    // Interpolate UVs and vertex colors where the near plane clips the first mesh.
    {
        Scene s;
        RenderFrameOutput f;
        f.camera = MakeCam(5.0f, 1.0f, 20.0f);
        SceneMesh straddle{};
        straddle.layer = 1u;
        straddle.vertices = {{{-1, 0, 6}, {0, 0}, {1, 0, 0, 1}},
                             {{1, 0, 6}, {1, 0}, {1, 0, 0, 1}},
                             {{1, 0, 2}, {1, 1}, {0, 0, 1, 1}},
                             {{-1, 0, 2}, {0, 1}, {0, 0, 1, 1}}};
        straddle.indices = {0, 1, 2, 0, 2, 9, 0, 2, 3, 0};
        SceneMesh culled{};
        culled.layer = 1u;
        culled.vertices = {{{-1, 0, 8}, {}, {1, 1, 1, 1}},  {{1, 0, 8}, {}, {1, 1, 1, 1}},
                           {{0, 1, 9}, {}, {1, 1, 1, 1}},   {{-1, 0, -30}, {}, {1, 1, 1, 1}},
                           {{1, 0, -30}, {}, {1, 1, 1, 1}}, {{0, 1, -32}, {}, {1, 1, 1, 1}}};
        f.world_meshes = {straddle, culled};
        AppendWorldGeometry(s, f, {1280u, 720u}, empty_tex);
        REQUIRE(s.vertices.size() == 9u);
        REQUIRE(s.batches.size() == 1u);
        CHECK(s.batches.front().count == s.vertices.size());
        CHECK(s.batches.front().source_world_mesh == 0u);
        bool saw_blend = false;
        for (const auto& v : s.vertices) {
            CHECK((v.position.z >= 0.0f && v.position.z <= 1.0f));
            if (v.position.z == doctest::Approx(0.0f)) {
                saw_blend |= (v.texel.y == doctest::Approx(0.5f) && v.color.x == doctest::Approx(0.5f) &&
                              v.color.z == doctest::Approx(0.5f));
            }
        }
        CHECK(saw_blend);
    }
    CheckCameraProjection();
    CheckWorldTextureLifetime();
}

TEST_CASE("world_scene: shared index planes resolve compact, full and overridden palette rows once per edit") {
    rhi::Device dev;
    WorldTextureMap cache;
    auto bridge = std::make_unique<HostBridge>();
    auto& frame = bridge->frame;
    auto& image = frame.textures.emplace_back();
    image.id = 7u;
    image.width = 3u;
    image.height = 2u;
    image.row_pitch_align = 4u;
    image.format = contract::kTextureFormatR8Indexed16;
    image.rgba8 = {byte{1}, byte{1}, byte{0}, byte{99}, byte{0}, byte{1}, byte{1}, byte{99}};
    auto& colors = frame.palettes.emplace_back(10u, std::vector<u32>(32u)).second;
    colors[1] = 0x77332211u;
    colors[17] = 0xffeeddccu;
    auto& mesh = frame.world_meshes.emplace_back();
    mesh.texture_id = image.id;
    mesh.palette_id = 10u;
    auto& sprite = frame.world_sprites.emplace_back();
    sprite.texture_id = image.id;
    sprite.palette_id = 10u;
    sprite.palette_row = 1u;
    bridge->retained_meshes.emplace(3u, mesh);
    auto& draw = frame.retained_mesh_draws.emplace_back();
    draw.mesh_handle = 3u;
    const auto sync = [&] { return SyncWorldTextures(dev, cache, frame, bridge.get()); };
    const auto read = [&](PaletteBinding binding, u32 color) {
        const auto handle = LookupWorldTexture(cache, image.id, nullptr, binding);
        std::vector<byte> pixels;
        REQUIRE(dev.DownloadTextureRgba8(handle, pixels));
        const std::array<u32, 6u> expected{color, color, 0u, 0u, color, color};
        CHECK(std::ranges::equal(pixels, std::as_bytes(std::span{expected})));
        return handle;
    };
    REQUIRE(sync() == TextureSync::Uploaded);
    const auto first = read({10u, 0u}, colors[1]);
    const auto second = read({10u, 1u}, colors[17]);
    CHECK(first != second);
    CHECK(dev.GetUploadStats().texture_uploads == 2u);
    dev.ResetUploadStats();
    REQUIRE(sync() == TextureSync::Unchanged);
    CHECK((dev.GetUploadStats().texture_uploads == 0u && dev.GetUploadStats().uploads_skipped_dedup == 0u));
    colors[17] = 0x88554433u;
    REQUIRE(sync() == TextureSync::Uploaded);
    CHECK(dev.GetUploadStats().texture_uploads == 1u);
    CHECK(read({10u, 1u}, colors[17]) == second);

    frame.world_meshes.clear();
    frame.world_sprites.clear();
    draw.palette_id = 11u;
    draw.palette_row = 1u;
    frame.palettes.emplace_back(11u, std::vector<u32>(512u)).second[511] = 0xaa445566u;
    image.format = contract::kTextureFormatR8Indexed;
    std::ranges::replace(image.rgba8, byte{1}, byte{255});
    ++image.revision;
    REQUIRE(sync() == TextureSync::Uploaded);
    CHECK((!dev.Valid(first) && !dev.Valid(second)));
    const auto retained = read({11u, 1u}, 0xaa445566u);
    draw.palette_row = 2u;
    CHECK(sync() == TextureSync::Failed);
    image.format = contract::kTextureFormatRGBA8;
    image.row_pitch_align = 16u;
    const std::array<u32, 8u> padded{1u, 1u, 0u, 99u, 0u, 1u, 1u, 99u};
    const auto bytes = std::as_bytes(std::span{padded});
    image.rgba8.assign(bytes.begin(), bytes.end());
    REQUIRE(sync() == TextureSync::Uploaded);
    CHECK(!dev.Valid(retained));
    const auto color_texture = read({}, 1u);
    frame.textures.clear();
    REQUIRE(sync() == TextureSync::Unchanged);
    CHECK(!dev.Valid(color_texture));
}

void CheckTextureUploads() {
    CHECK((ClampRenderExtentToLimit({1280u, 720u}, 8192u) == UVec2{1280u, 720u} &&
           ClampRenderExtentToLimit({16384u, 9216u}, 8192u) == UVec2{8192u, 4608u} &&
           ClampRenderExtentToLimit({4608u, 16384u}, 8192u) == UVec2{2304u, 8192u} &&
           ClampRenderExtentToLimit({1280u, 720u}, 0u) == UVec2{1280u, 720u}));
    Device dev;
    if (!dev.IsReady()) return;
    Texture tex{};
    CHECK((!tex.Resize(dev, {Device::Capabilities().max_texture_dim + 1u, 16u}, true) && !tex.handle.Valid() &&
           tex.size == UVec2{0u, 0u}));
    REQUIRE((tex.Resize(dev, {16u, 16u}, true) && tex.handle.Valid() && tex.size == UVec2{16u, 16u}));

    std::vector<byte> buf(64u, byte{0x33u});
    dev.ResetUploadStats();
    REQUIRE((tex.UploadAsset(dev, {7u, 1u}, {4u, 4u}, buf) && dev.GetUploadStats().texture_uploads == 1u));
    REQUIRE((tex.UploadAsset(dev, {7u, 1u}, {4u, 4u}, buf) && dev.GetUploadStats().texture_uploads == 1u));
    buf[0] = byte{0x99u};
    REQUIRE((tex.UploadAsset(dev, {7u, 2u}, {4u, 4u}, buf) && dev.GetUploadStats().texture_uploads == 2u));

    RenderImage img{};
    img.width = img.height = 4u;
    img.view = buf;
    buf[0] = byte{0xAAu};
    REQUIRE((tex.Upload(dev, img) && dev.GetUploadStats().texture_uploads == 3u));
    buf[0] = byte{0xBBu};
    REQUIRE((tex.Upload(dev, img) && dev.GetUploadStats().texture_uploads == 4u));
    const std::array mips{DecodedTextureMip{2u, 2u, std::vector<byte>(16u, byte{0x55u})},
                          DecodedTextureMip{1u, 1u, std::vector<byte>(4u, byte{0xCCu})}};
    dev.ResetUploadStats();
    REQUIRE(tex.UploadAsset(dev, {7u, 3u}, {4u, 4u}, buf, TextureFormat::RGBA8Unorm, mips));
    CHECK_FALSE(tex.UploadAsset(dev, {7u, 4u}, {4u, 4u}, buf, TextureFormat::RGBA8Unorm, std::span{mips}.last(1u)));
    REQUIRE(tex.UploadAsset(dev, {7u, 3u}, {4u, 4u}, buf, TextureFormat::RGBA8Unorm, mips));
    CHECK(dev.GetUploadStats().texture_uploads == 3u);
    REQUIRE(tex.UploadAsset(dev, {7u, 3u}, {4u, 4u}, buf));
    CHECK(dev.GetUploadStats().texture_uploads == 4u);
    dev.DestroyTexture(tex.handle);
}

void CheckPostAndUIIsolation() {
    rhi::DeviceCapabilities disc{};
    disc.supports_hdr_float = disc.supports_compute = disc.supports_depth_mrt = true;
    auto uma = disc;
    uma.is_handheld_apu = true;
    auto sw = disc;
    sw.is_software_rasterizer = true;
    const auto bal = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    const auto uma_plan = PlanHd2dPasses(bal, 1280u, 720u, uma);
    const auto sw_eff = ResolveEffectivePostConfig(bal, sw);
    CHECK(ResolveBloomDownsampleDivisor(disc) == 2u);
    CHECK(ResolveBloomDownsampleDivisor(uma) == 4u);
    REQUIRE_FALSE(uma_plan.passes.empty());
    CHECK(uma_plan.passes.front().kind == Hd2dPassKind::BloomExtract);
    CHECK(uma_plan.passes.front().target_width_px == 320u);
    CHECK(uma_plan.passes.front().target_height_px == 180u);
    CHECK_FALSE(sw_eff.bloom.enabled);
    CHECK_FALSE(sw_eff.diorama_details);

    DisplayInput w169{};
    w169.drawable_width = w169.logical_width = 1280;
    w169.drawable_height = w169.logical_height = 720;
    const auto dir_p = ResolveViewportPlan(w169, {.aspect_mode = DisplayAspectMode::Auto});
    const auto off_p = ResolveViewportPlan(w169, {.aspect_mode = DisplayAspectMode::Classic4x3});
    const auto iso_d = ResolveUiIsolationPlan(dir_p, UiIsolationMode::Classic4x3ZeroOverscan);
    const auto iso_o = ResolveUiIsolationPlan(off_p, UiIsolationMode::Classic4x3ZeroOverscan);
    CHECK((!dir_p.uses_offscreen_target && off_p.uses_offscreen_target && iso_d.zero_overscan && iso_o.zero_overscan &&
           iso_d.logical_size == UVec2{320u, 240u} && iso_d.active_rect == DisplayRectPx{160, 0, 960, 720} &&
           iso_o.active_rect == iso_d.active_rect));
    const auto cd = ScreenToLogical({640, 360}, dir_p, UiIsolationMode::Classic4x3ZeroOverscan);
    const auto co = ScreenToLogical({640, 360}, off_p, UiIsolationMode::Classic4x3ZeroOverscan);
    const auto corner = ScreenToLogical({160, 0}, dir_p, UiIsolationMode::Classic4x3ZeroOverscan);
    const auto margin = ScreenToLogical({80, 360}, dir_p, UiIsolationMode::Classic4x3ZeroOverscan);
    const auto rt = ScreenToLogical(LogicalToScreen({240, 180}, iso_d.active_rect, {320, 240}), off_p,
                                    UiIsolationMode::Classic4x3ZeroOverscan);
    const auto at = [](const auto& point, Vec2 expected) {
        return point.inside && point.logical.x == doctest::Approx(expected.x) &&
               point.logical.y == doctest::Approx(expected.y);
    };
    CHECK(at(cd, {160, 120}));
    CHECK(at(co, {160, 120}));
    CHECK(at(corner, {0, 0}));
    CHECK_FALSE(margin.inside);
    CHECK(at(rt, {240, 180}));
}

TEST_CASE("scene: batch sorting, UI merging, texture caching, and renderer/post/UI isolation") {
    Scene s;
    auto mk = [](i32 layer, u32 ord, bool op, u32 tex, BlendMode b = BlendMode::Alpha) {
        Batch bt{};
        bt.layer = layer;
        bt.image = {tex, 1u};
        bt.start = static_cast<usize>(ord) * 3u;
        bt.count = 3u;
        bt.blend = b;
        bt.depth_test = bt.depth_write = op;
        bt.use_nearest_sampler = true;
        bt.reorderable_opaque = IsReorderableOpaqueBatch(b, op, op, false, false);
        bt.order = ord;
        return bt;
    };
    s.batches = {
        mk(20, 0, false, 1), mk(20, 1, true, 2),  mk(20, 2, false, 3, BlendMode::Additive),
        mk(20, 3, false, 0), mk(20, 4, false, 4),
    };
    SortSceneBatches(s);
    for (u32 i = 0; i < 5u; ++i) CHECK(s.batches[i].order == i);

    s.batches = {mk(1024, 0, false, 1), mk(-5, 1, false, 2), mk(16, 2, false, 3), mk(0, 3, false, 4)};
    SortSceneBatches(s);
    CHECK((s.batches[0].layer == -5 && s.batches[1].layer == 0 && s.batches[2].layer == 16 &&
           s.batches[3].layer == 1024));

    s.batches = {mk(1, 0, true, 10), mk(1, 1, true, 20), mk(1, 2, true, 10), mk(1, 3, false, 99), mk(1, 4, true, 10)};
    SortSceneBatches(s);
    CHECK((s.batches[0].image.index == 10u && s.batches[1].image.index == 10u && s.batches[2].image.index == 20u &&
           s.batches[3].order == 3u && s.batches[4].order == 4u));

    // A sampler, blend, texture, clip or flash change must end the current UI batch.
    auto ui = [](usize st, TextureHandle t, bool near, BlendMode b, ScissorRect sc, bool fl = false) {
        Batch bt{};
        bt.layer = kUiOverlayMinLayer;
        bt.image = t;
        bt.start = st;
        bt.count = kQuadVertexCount;
        bt.indexed_quads = true;
        bt.blend = b;
        bt.solid_flash = fl;
        bt.use_nearest_sampler = near;
        bt.has_scissor = true;
        bt.scissor = sc;
        return bt;
    };
    const TextureHandle t1{1, 1};
    const TextureHandle t2{2, 1};
    const ScissorRect sa{0, 0, 100, 100};
    const ScissorRect sb{10, 10, 80, 80};
    s.batches = {ui(0, t1, true, BlendMode::Alpha, sa),           ui(4, t1, true, BlendMode::Alpha, sa),
                 ui(8, t1, false, BlendMode::Alpha, sa),          ui(12, t1, false, BlendMode::Additive, sa),
                 ui(16, t2, false, BlendMode::Additive, sa),      ui(20, t2, false, BlendMode::Additive, sb),
                 ui(24, t2, false, BlendMode::Additive, sb, true)};
    MergeAdjacentCompatibleBatches(s);
    REQUIRE(s.batches.size() == 6u);
    CHECK((s.batches[0].start == 0u && s.batches[0].count == 2u * kQuadVertexCount &&
           !s.batches[1].use_nearest_sampler && s.batches[2].blend == BlendMode::Additive && s.batches[3].image == t2 &&
           s.batches[4].scissor.x == 10 && s.batches[5].solid_flash));
    CheckTextureUploads();
    CheckPostAndUIIsolation();
}

void CheckSceneColorCache(RenderFrameOutput& frame) {
    Renderer r;
    if (!r.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;
    auto post = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    post.bloom.enabled = true;
    r.SetPostConfig(post);

    auto& texture = frame.textures.emplace_back();
    texture.id = 1u;
    texture.width = texture.height = 1u;
    texture.format = contract::kTextureFormatR8Indexed16;
    texture.rgba8 = {byte{1}};
    auto& palette = frame.palettes.emplace_back(2u, std::vector<u32>{0u, 0xff00ff00u}).second;
    frame.world_sprites.front().texture_id = texture.id;
    frame.world_sprites.front().palette_id = 2u;
    REQUIRE(r.Draw(frame, 320u, 240u));
    CHECK((r.SceneColorCacheMisses() == 1u && r.SceneColorCacheHits() == 0u));

    frame.quads[0].x = 0.25f;
    frame.quads[0].rgba = {0.9f, 0.2f, 0.2f, 0.95f};
    REQUIRE(r.Draw(frame, 320u, 240u));
    CHECK((r.SceneColorCacheHits() == 1u && r.SceneColorCacheMisses() == 1u));

    const auto anchor = r.VisualFx().MapScreen(160.0f, 120.0f);
    CHECK(r.VisualFx()
              .Dispatch(MakeCombatMotif(CombatMotifId::FireBurst, {.anchor = anchor}), r.WeatherParticles())
              .emitted_particles > 0u);
    REQUIRE(r.Draw(frame, 320u, 240u));
    CHECK(r.SceneColorCacheMisses() == 2u);

    r.VisualFx().Reset();
    r.WeatherParticles().Clear();
    REQUIRE(r.Draw(frame, 320u, 240u));
    const u64 settled = r.SceneColorCacheMisses();
    REQUIRE(r.Draw(frame, 320u, 240u));
    CHECK(r.SceneColorCacheHits() >= 2u);
    REQUIRE(r.Draw(frame, 640u, 480u));
    CHECK(r.SceneColorCacheMisses() == settled + 1u);
    REQUIRE((r.ReloadShaders() && r.Draw(frame, 640u, 480u)));
    CHECK(r.SceneColorCacheMisses() == settled + 2u);
    palette[1] = 0xffff0000u;
    REQUIRE(r.Draw(frame, 640u, 480u));
    CHECK(r.SceneColorCacheMisses() == settled + 3u);
    REQUIRE(r.Draw(frame, 640u, 480u));
    CHECK(r.SceneColorCacheMisses() == settled + 3u);
}

TEST_CASE("renderer: diorama UI isolation, oversized res clamp, and owned scene_color cache") {
    Renderer r;
    if (!r.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;

    RenderFrameOutput frame{};
    frame.camera = MakeCam(8.0f, 0.5f, 100.0f);
    frame.environment.hd_lighting = true;
    SceneSprite sp{};
    sp.size = {1, 1};
    frame.world_sprites.push_back(sp);
    frame.quads.push_back({.x = 0.05f,
                           .y = 0.05f,
                           .w = 0.25f,
                           .h = 0.15f,
                           .rgba = {0.1f, 0.2f, 0.8f, 0.9f},
                           .layer = kUiOverlayMinLayer});

    DisplayConfig c43{.aspect_mode = DisplayAspectMode::Classic4x3};
    r.SetDisplayConfig(c43);
    auto diorama = MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp);
    diorama.diorama_details = diorama.bloom.enabled = true;
    r.SetPostConfig(diorama);
    CHECK(r.Draw(frame, 320u, 240u));
    r.SetPostConfig(MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp));
    CHECK(r.Draw(frame, 320u, 240u));

    auto over = c43;
    over.internal_res = {0u, r.Caps().max_texture_dim + 1024u, 240u};
    r.SetDisplayConfig(over);
    CHECK(r.Draw(frame, 320u, 240u));

    if (r.Caps().is_software_rasterizer || !rhi::HasHdrTargetSupport(r.Caps())) return;
    CheckSceneColorCache(frame);
}

TEST_CASE("shader_library: embedded modules, dev > vfs > embedded precedence, and post_pass validation") {
    CHECK((EmbeddedShaderCount() >= 14u && FindEmbeddedShader("common/scene_header.glsl") &&
           FindEmbeddedShader("scene/scene.vert") && FindEmbeddedShader("scene/world.vert") &&
           FindEmbeddedShader("post/present_crt.frag") && !FindEmbeddedShader("missing/nope.frag")));

    const StrView key = "scene/scene.frag";
    const StrView embedded = FindEmbeddedShader(key).value_or(StrView{});
    REQUIRE_FALSE(embedded.empty());

    auto mount = io::MakeMemoryMount({
        {"assets/shaders/scene/scene.frag", fixtures::ToBytes("// semantic override\n")},
        {"shaders/scene/scene.frag", fixtures::ToBytes("// legacy override\n")},
        {"shaders/post/present_linear.frag", fixtures::ToBytes("// legacy fallback\n")},
        {"assets/shaders/post/custom_a.frag", fixtures::ToBytes("// pass a\n")},
        {"assets/shaders/post/custom_b.frag", fixtures::ToBytes("// pass b\n")},
        {"assets/shaders/post_pass.toml",
         fixtures::ToBytes("[[passes]]\nid=\"pass_b\"\nshader=\"post/"
                           "custom_b.frag\"\nafter=\"pass_a\"\nbefore=\"before_ui\"\nbudget_ms=0.75\nrender_targets=1\n"
                           "[[passes]]\nid=\"pass_a\"\nshader=\"post/"
                           "custom_a.frag\"\nanchor=\"after_tonemap\"\nbudget_ms=1.0\nrender_targets=2\n")},
    });
    REQUIRE(mount.has_value());
    io::Vfs vfs;
    vfs.Add(*mount);

    ShaderResolveResult res{};
    CHECK((ResolveShaderSource({key, {}, nullptr, embedded}, res) && !res.overridden && res.source == embedded));
    CHECK((ResolveShaderSource({key, {}, &vfs, embedded}, res) && res.overridden &&
           res.path == "assets/shaders/scene/scene.frag" && res.source == "// semantic override\n"));
    CHECK((ResolveShaderSource({"post/present_linear.frag", {}, &vfs, embedded}, res) && res.overridden &&
           res.path == "shaders/post/present_linear.frag" && res.source == "// legacy fallback\n"));

    const fixtures::TemporaryDirectory tmp;
    fixtures::WriteTextFile(tmp.Path() / key, "// dev override\n");
    const Str dev_dir = PathToUtf8(tmp.Path());
    CHECK((ResolveShaderSource({key, dev_dir, &vfs, embedded}, res) && res.overridden &&
           res.source == "// dev override\n"));
    CHECK((ResolveShaderSource({"post/present_linear.frag", dev_dir, nullptr, embedded}, res) && !res.overridden &&
           res.source == embedded));

    Str err;
    const auto man = LoadValidatedPostPassManifest(vfs, "post_pass.toml", {}, &err);
    REQUIRE_MESSAGE(man.has_value(), err);
    CHECK((man->path == "assets/shaders/post_pass.toml" && man->ordered_passes.size() == 2u &&
           man->ordered_passes[0].id == "pass_a" && man->ordered_passes[1].id == "pass_b" &&
           man->total_budget_ms == doctest::Approx(1.75f) && man->total_render_targets == 3u));

    struct BadPost {
        StrView toml;
        PostPassValidationError err;
    };
    for (const auto& tc : std::array<BadPost, 5>{{
             {"[[passes]]\nid=\"m\"\nshader=\"post/custom_a.frag\"\nanchor=\"missing_anchor\"\nbudget_ms=0.5\n",
              PostPassValidationError::MissingAnchor},
             {"[[passes]]\nid=\"a\"\nshader=\"post/"
              "custom_a.frag\"\nafter=\"b\"\nbudget_ms=0.5\n[[passes]]\nid=\"b\"\nshader=\"post/"
              "custom_b.frag\"\nafter=\"a\"\nbudget_ms=0.5\n",
              PostPassValidationError::DependencyCycle},
             {"[[passes]]\nid=\"self\"\nshader=\"post/custom_a.frag\"\nafter=\"self\"\nbudget_ms=0.25\n",
              PostPassValidationError::DependencyCycle},
             {"[[passes]]\nid=\"h\"\nshader=\"post/custom_a.frag\"\nanchor=\"after_tonemap\"\nbudget_ms=2.5\n",
              PostPassValidationError::BudgetExceeded},
             {"[[passes]]\nid=\"p1\"\nshader=\"post/custom_a.frag\"\nanchor=\"after_tonemap\"\nbudget_ms=1.5\n"
              "[[passes]]\nid=\"p2\"\nshader=\"post/custom_a.frag\"\nanchor=\"after_tonemap\"\nbudget_ms=1.5\n"
              "[[passes]]\nid=\"p3\"\nshader=\"post/custom_a.frag\"\nanchor=\"after_tonemap\"\nbudget_ms=1.5\n",
              PostPassValidationError::BudgetExceeded},
         }}) {
        const auto r = ParseAndValidatePostPassToml(tc.toml);
        CHECK((!r.has_value() && r.error() == tc.err));
    }
}

TEST_CASE("visual_fx: 25 motifs, lights/shadows, zero-alloc step, layers, culling, pulses, Oklab, and weather TOML") {
    // 1. All 25 combat motifs + unbounded local lights + >32 shadow casters into Scene::AppendFxGeometry.
    WeatherParticlePool pool;
    pool.Seed(99u);
    VisualFxSystem fx;
    fx.SetViewportSize(320.0f, 240.0f);
    const auto origin = fx.MapScreen(90.0f, 140.0f);
    const auto anchor = fx.MapScreen(210.0f, 110.0f);
    for (u8 i = 0; i < kCombatMotifCount; ++i) {
        const auto id = static_cast<CombatMotifId>(i);
        pool.Clear();
        const auto m = MakeCombatMotif(id, {.anchor = anchor,
                                            .origin = origin,
                                            .level = 2,
                                            .intensity = 1.0f,
                                            .pigment_hint = static_cast<u8>(i % 4u),
                                            .has_trajectory = true});
        CHECK((!CombatMotifName(id).empty() && m.kind == VisualMotifKind::CombatProcedural &&
               m.primary.animated_lifetime && m.emit_primary && m.emit_secondary &&
               fx.Dispatch(m, pool).emitted_particles > 0u));
    }
    fx.Reset();
    pool.Clear();
    for (u32 i = 0; i < kMaxLocalLightSlots; ++i)
        CHECK(fx.SubmitLocalLight({.position = {40.0f * static_cast<f32>(i + 1u), 100, 0},
                                   .radius = 48,
                                   .linear_color = {1, 0.7f, 0.3f},
                                   .intensity = 0.25f + 0.1f * static_cast<f32>(i),
                                   .source_id = i + 1u,
                                   .active = true}));
    constexpr u32 kShadowTestCount = 40u;
    for (u32 i = 0; i < kShadowTestCount; ++i)
        CHECK(fx.SubmitShadowCaster({.anchor_pos = {30.0f * static_cast<f32>(i + 1u), 120, 0},
                                     .foot_pos = {30.0f * static_cast<f32>(i + 1u), 128, 0},
                                     .radius = 12,
                                     .opacity = 0.8f,
                                     .entity_id = 100u + i,
                                     .active = true}));
    (void)fx.Dispatch(MakeCombatMotif(CombatMotifId::ThunderStrike, {.anchor = anchor}), pool);
    pool.Step(0.05f, WeatherPreset::Clear);
    Scene fx_scene;
    fx_scene.AppendFxGeometry(fx, pool, {320u, 240u});
    CHECK((fx.ActiveLocalLightCount() == kMaxLocalLightSlots && fx.ActiveShadowCasterCount() == kShadowTestCount &&
           fx_scene.local_lights.count >= kMaxLocalLightSlots &&
           fx_scene.quad_vertices.size() >= kShadowTestCount * kQuadVertexCount && !fx_scene.batches.empty()));

    // 2. Growable noexcept steady-state step + depth-ordered layers + top-12 brightest lights.
    std::vector<WeatherParticleVertex> verts(kInitialWeatherParticleCapacity * 2u * kVerticesPerWeatherParticle);
    std::array<ParticleLight, kMaxWeatherParticleLights> lights{};
    static_assert(noexcept(pool.Step(0.016f, WeatherPreset::Embers)) && noexcept(pool.Emit(ParticleEmitParams{})) &&
                  noexcept(pool.FillParticleVertices(verts, 426.0f, 240.0f)) &&
                  noexcept(pool.FillParticleLights(lights, 426.0f)) && noexcept(fx.Step(0.016f)) &&
                  noexcept(fx.Dispatch(VisualMotifDesc{}, pool)));
    pool.Clear();
    pool.Seed(1337u);
    fx.Reset();
    fx.SetViewportSize(426.0f, 240.0f);
    usize tv = 0;
    usize tl = 0;
    const auto a2 = fx.MapScreen(160.0f, 120.0f);
    for (u32 f = 0; f < 120u; ++f) {
        if ((f % 15u) == 0u) {
            auto m = MakeActiveSpellStreamMotif(a2, kElementBitFire, 2, true);
            m.luminance = VisualLuminanceTier::ElementalGlow;
            m.use_preset_impulse = true;
            m.impulse_preset = LightImpulsePreset::Fire;
            m.preset_impulse_scale = 0.8f;
            m.trigger_wave = true;
            m.wave = {.screen_x = 160,
                      .screen_y = 120,
                      .intensity = 0.30f,
                      .radius = 54,
                      .duration_sec = 0.24f,
                      .color_rgb = 0xFF8833u,
                      .shockwave = true};
            (void)fx.Dispatch(m, pool);
        }
        pool.Step(1.0f / 60.0f, WeatherPreset::Embers, 1.0f);
        fx.Step(1.0f / 60.0f);
        if (verts.size() < pool.ActiveCount() * kVerticesPerWeatherParticle) {
            verts.resize(pool.ActiveCount() * kVerticesPerWeatherParticle);
        }
        const usize vc = pool.FillParticleVertices(verts, 426.0f, 240.0f);
        const usize lc = pool.FillParticleLights(lights, 426.0f);
        CHECK(((vc % kVerticesPerWeatherParticle) == 0u && lc <= kMaxWeatherParticleLights));
        tv += vc;
        tl += lc;
    }
    CHECK((tv > 0u && tl > 0u));

    pool.Clear();
    pool.Seed(42u);
    CHECK(pool.Emit({.kind = ParticleKind::StarGlimmer,
                     .layer = ParticleLayer::EffectFront,
                     .count = 2u,
                     .origin_x = 0.5f,
                     .origin_y = 0.5f,
                     .speed = 0.01f,
                     .life_sec = 2,
                     .emissive = 0.95f,
                     .color_rgb = 0xFFE888u}) == 2u);
    CHECK(pool.Emit({.kind = ParticleKind::Ember,
                     .layer = ParticleLayer::Effect,
                     .count = 3u,
                     .origin_x = 0.4f,
                     .origin_y = 0.6f,
                     .speed = 0.01f,
                     .life_sec = 2,
                     .emissive = 0.55f,
                     .color_rgb = 0xFF6622u}) == 3u);
    pool.Step(0.25f, WeatherPreset::Clear);
    REQUIRE(pool.FillParticleVertices(verts, 320, 240) == 5u * kVerticesPerWeatherParticle);
    for (usize q = 0; q < 5u; ++q)
        CHECK(verts[q * kVerticesPerWeatherParticle].kind ==
              doctest::Approx(static_cast<f32>(q < 3u ? ParticleKind::Ember : ParticleKind::StarGlimmer)));

    pool.Clear();
    for (u32 i = 0; i < 16u; ++i)
        CHECK(pool.Emit({.kind = ParticleKind::Ember,
                         .layer = ParticleLayer::Effect,
                         .count = 1u,
                         .origin_x = 0.5f,
                         .origin_y = 0.5f,
                         .life_sec = 2,
                         .emissive = 0.4f + static_cast<f32>(i) * 0.1f,
                         .color_rgb = 0xFFAA44u}) == 1u);
    pool.Step(0.3f, WeatherPreset::Clear);
    REQUIRE(pool.FillParticleLights(lights, 320) == kMaxWeatherParticleLights);
    for (usize i = 1; i < kMaxWeatherParticleLights; ++i) CHECK(lights[i - 1].intensity >= lights[i].intensity);

    // 3. In-view culling, vanilla_disabled, and 4-slot impact pulse ring.
    pool.Clear();
    fx.Reset();
    fx.SetViewportSize(320.0f, 240.0f);
    const auto off = fx.MapScreen(-120, 120);
    const auto on = fx.MapScreen(160, 120);
    auto off_m = MakeMicroPresenceMotif(off, {.kind = ParticleKind::HolyMote,
                                              .count = 4,
                                              .spread_x = 0.04f,
                                              .spread_y = 0.04f,
                                              .speed = 0.1f,
                                              .size = 1,
                                              .life_sec = 0.6f,
                                              .emissive = 0.8f,
                                              .color_rgb = 0xFFFFFFu});
    off_m.luminance = VisualLuminanceTier::ElementalGlow;
    off_m.custom_impulse_peak = 0.2f;
    off_m.trigger_wave = true;
    off_m.wave = {.intensity = 0.3f, .duration_sec = 0.25f};
    const auto c_res = fx.Dispatch(off_m, pool);
    CHECK((!off.in_view && on.in_view && c_res.emitted_particles == 0u && c_res.impulse_id == 0u &&
           !c_res.wave_triggered));

    auto on_m = MakePillarAndGlimmerMotif(
        on,
        {.pigment = {0xFFE890u, 0xFF8833u}, .beam_count = 3, .glimmer_count = 4, .beam_alpha = 0.4f, .emissive = 0.8f});
    on_m.luminance = VisualLuminanceTier::RadiantUltimate;
    on_m.custom_impulse_peak = 0.2f;
    on_m.trigger_wave = true;
    on_m.wave = {.intensity = 0.35f, .duration_sec = 0.3f};
    fx.SetPolicy({.vanilla_disabled = true});
    const auto d_res = fx.Dispatch(on_m, pool);
    CHECK((d_res.emitted_particles == 0u && d_res.impulse_id == 0u && !d_res.wave_triggered &&
           !fx.TriggerImpactPulse(on_m.wave)));
    fx.SetPolicy({.vanilla_disabled = false});
    const auto a_res = fx.Dispatch(on_m, pool);
    CHECK((a_res.emitted_particles == 7u && a_res.impulse_id > 0u && a_res.wave_triggered &&
           fx.ActiveLocalLightCount() == 1u && fx.ActiveImpactPulseCount() == 1u));

    CHECK((EvaluateImpactPulseEnvelope(0.0f, 0.228f) == doctest::Approx(0.0f) &&
           EvaluateImpactPulseEnvelope(kImpactPulseAttackSec * 0.5f, 0.228f) == doctest::Approx(0.5f) &&
           EvaluateImpactPulseEnvelope(kImpactPulseAttackSec, 0.228f) == doctest::Approx(1.0f) &&
           EvaluateImpactPulseEnvelope(kImpactPulseAttackSec + 0.100f, 0.228f) == doctest::Approx(0.25f) &&
           EvaluateImpactPulseEnvelope(0.228f, 0.228f) == doctest::Approx(0.0f)));
    VisualFxSystem pfx;
    CHECK(pfx.TriggerImpactPulse({.intensity = 0.20f, .duration_sec = 0.20f, .color_rgb = 0x111111u}));
    pfx.Step(0.05f);
    CHECK((pfx.TriggerImpactPulse({.intensity = 0.30f, .duration_sec = 0.40f, .color_rgb = 0x222222u}) &&
           pfx.TriggerImpactPulse({.intensity = 0.35f, .duration_sec = 0.40f, .color_rgb = 0x333333u}) &&
           pfx.TriggerImpactPulse({.intensity = 0.40f, .duration_sec = 0.40f, .color_rgb = 0x444444u}) &&
           pfx.TriggerImpactPulse({.intensity = 0.50f, .duration_sec = 0.228f, .color_rgb = 0x555555u}) &&
           pfx.ActiveImpactPulseCount() == kImpactPulseSlotCount && pfx.ImpactPulses()[0].color_rgb == 0x555555u));
    pfx.Step(kImpactPulseAttackSec);
    ImpactPulse peak{};
    REQUIRE((pfx.QueryPeakImpactPulse(peak) && peak.color_rgb == 0x555555u &&
             peak.current_intensity == doctest::Approx(0.50f).epsilon(1e-3f)));
    pfx.Step(0.100f);
    CHECK(pfx.ImpactPulses()[0].current_intensity == doctest::Approx(0.125f).epsilon(1e-3f));
    pfx.Step(1.0f);
    CHECK((pfx.ActiveImpactPulseCount() == 0u && !pfx.QueryPeakImpactPulse(peak)));

    // 4. Oklab accuracy, elemental signatures, aura tiers, 3-light cap, weather TOML & round-trips.
    for (const Vec3& c :
         std::array<Vec3, 6>{{{0, 0, 0}, {1, 1, 1}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0.25f, 0.65f, 0.90f}}}) {
        const Vec3 r = OklabToSrgb(SrgbToOklab(c));
        CHECK((r.x == doctest::Approx(c.x).epsilon(1e-4f) && r.y == doctest::Approx(c.y).epsilon(1e-4f) &&
               r.z == doctest::Approx(c.z).epsilon(1e-4f)));
    }
    const Vec3 gl = OklabToLinearRgb(LinearRgbToOklab({0, 1, 0}));
    const Vec3 neg = OklabToLinearRgb(LinearRgbToOklab({-0.15f, 0.50f, -0.25f}));
    CHECK((gl.x == doctest::Approx(0.0f).epsilon(1e-4f) && gl.y == doctest::Approx(1.0f).epsilon(1e-4f) &&
           gl.z == doctest::Approx(0.0f).epsilon(1e-4f) && neg.x == doctest::Approx(-0.15f).epsilon(1e-4f) &&
           neg.y == doctest::Approx(0.50f).epsilon(1e-4f) && neg.z == doctest::Approx(-0.25f).epsilon(1e-4f)));
    const Vec3 a0 = LerpOklabSrgb({1, 0.55f, 0.15f}, {0.20f, 0.60f, 0.95f}, 0.0f);
    const Vec3 a1 = LerpOklabSrgb({1, 0.55f, 0.15f}, {0.20f, 0.60f, 0.95f}, 1.0f);
    CHECK((a0.x == doctest::Approx(1.0f).epsilon(1e-4f) && a1.z == doctest::Approx(0.95f).epsilon(1e-4f) &&
           LerpOklabRgb24(0xFFE07Au, 0x389CF0u, 0.0f) == 0xFFE07Au &&
           LerpOklabRgb24(0xFFE07Au, 0x389CF0u, 1.0f) == 0x389CF0u));

    CHECK((ResolveElementalSignature(kElementBitFire).element == ElementKind::Fire &&
           ResolveElementalSignature(kElementBitIce).element == ElementKind::Ice &&
           ResolveElementalSignature(kElementBitThunder).element == ElementKind::Thunder &&
           ResolveElementalSignature(kElementBitWind).element == ElementKind::Wind &&
           ResolveElementalSignature(kElementBitHoly).element == ElementKind::Holy &&
           ResolveElementalSignature(kElementBitEarth).element == ElementKind::Earth &&
           ResolveElementalSignature(kElementBitArcane).element == ElementKind::Arcane));
    CHECK((
        ResolveActorAuraSignature(
            {.aura_flags = static_cast<u8>(static_cast<u32>(kAuraFlagActive) | static_cast<u32>(kAuraFlagTransform) |
                                           static_cast<u32>(kAuraFlagWard)),
             .form_or_stat_hint = 4u})
                .priority == 5 &&
        ResolveActorAuraSignature(
            {.aura_flags = static_cast<u8>(static_cast<u32>(kAuraFlagActive) | static_cast<u32>(kAuraFlagWard) |
                                           static_cast<u32>(kAuraFlagStatBuff))})
                .priority == 4 &&
        ResolveActorAuraSignature({.aura_flags = kAuraFlagActive | kAuraFlagStance, .stance_focused = true}).priority ==
            3 &&
        ResolveActorAuraSignature({.aura_flags = kAuraFlagActive | kAuraFlagStatBuff, .form_or_stat_hint = 2u})
                .priority == 2 &&
        ResolveActorAuraSignature({.aura_flags = kAuraFlagActive | kAuraFlagPoisoned}).priority == 1));

    VisualFxSystem lfx;
    CHECK(lfx.SubmitLocalLight({.radius = 30, .intensity = 0.1f, .source_id = 1u, .active = true}));
    for (u32 id = 2u; id <= static_cast<u32>(kMaxLocalLightSlots) + 1u; ++id) {
        CHECK(lfx.SubmitLocalLight(
            {.radius = 30, .intensity = 0.3f + 0.05f * static_cast<f32>(id), .source_id = id, .active = true}));
    }
    bool has1 = false;
    bool has_last = false;
    for (const auto& s : lfx.LocalLights()) {
        has1 |= (s.source_id == 1u);
        has_last |= (s.source_id == static_cast<u32>(kMaxLocalLightSlots) + 1u);
    }
    CHECK((lfx.ActiveLocalLightCount() == kMaxLocalLightSlots && !has1 && has_last));
    CHECK(lfx.SubmitShadowCaster(
        {.anchor_pos = {10, 20, 0}, .foot_pos = {10, 22, 0}, .radius = 8, .entity_id = 77u, .active = true}));
    CHECK(lfx.SubmitShadowCaster(
        {.anchor_pos = {15, 25, 0}, .foot_pos = {15, 27, 0}, .radius = 8, .entity_id = 77u, .active = true}));
    CHECK((lfx.ActiveShadowCasterCount() == 1u && lfx.ShadowCasters()[0].foot_pos.x == doctest::Approx(15.0f)));
    CHECK(lfx.SubmitShadowCaster(
        {.foot_pos = {80, 90, 0}, .radius = 8, .entity_id = (1ULL << 48u) | 77u, .active = true}));
    CHECK(lfx.ActiveShadowCasterCount() == 2u);

    WeatherPresetTable wt{};
    REQUIRE(ParseWeatherPresetsToml(
        "schema = "
        "1\n[weather]\npreset=\"Rain\"\nintensity=1.25\nwind_x=-0.15\nwind_y=0.05\ntint=0x88CCFF\nlight_gain=1.5\n"
        "[area.12]\npreset=\"Blizzard\"\nintensity=1.8\nwind_x=-0.45\ntint_rgb=0xDDEEFF\n"
        "[area.42]\npreset=\"crystal\"\nintensity=0.9\nlight_gain=2.0\n"
        "[area.4096]\npreset=\"embers\"\nintensity=1.1\n",
        wt));
    const auto* area12 = wt.FindAreaOverride(12u);
    const auto* area42 = wt.FindAreaOverride(42u);
    const auto* area4096 = wt.FindAreaOverride(4096u);
    CHECK((wt.schema == 1u && wt.global.preset == WeatherPreset::Rain &&
           wt.global.intensity == doctest::Approx(1.25f) && wt.global.tint_rgb == 0x88CCFFu && wt.global.enabled &&
           area12 != nullptr && area12->preset == WeatherPreset::Blizzard && area42 != nullptr &&
           area42->preset == WeatherPreset::Crystal && area4096 != nullptr &&
           area4096->preset == WeatherPreset::Embers && wt.FindAreaOverride(7u) == nullptr));
    CHECK((!ParseWeatherPresetsToml("schema = 2\n[weather]\npreset=\"rain\"\n", wt) &&
           !ParseWeatherPresetsToml("not valid = [toml", wt)));
    for (u8 p = 0; p < kWeatherPresetCount; ++p)
        CHECK(FindWeatherPreset(WeatherPresetName(static_cast<WeatherPreset>(p))) == static_cast<WeatherPreset>(p));
    for (u8 k = 0; k < kParticleKindCount; ++k)
        CHECK(FindParticleKind(ParticleKindName(static_cast<ParticleKind>(k))) == static_cast<ParticleKind>(k));
}

void CheckMotionInterpolation() {
    const ScrollingSurfaceState p_uv{{0, 0, 0}, {0.90f, 0.20f}, 0.60f, 1u, true, false};
    const ScrollingSurfaceState c_uv{{2, 0, 0}, {0.10f, 0.40f}, 0.80f, 1u, true, false};
    const auto m_uv = InterpolateScrollingSurface(p_uv, c_uv, false, 0.5f);
    auto o_uv = c_uv;
    o_uv.skip_motion_interp = true;
    const auto s_uv = InterpolateScrollingSurface(p_uv, o_uv, false, 0.25f);
    CHECK((m_uv.position.x == doctest::Approx(1.0f) && m_uv.uv_offset.x == doctest::Approx(0.0f).epsilon(1e-4f) &&
           m_uv.uv_offset.y == doctest::Approx(0.30f) && m_uv.alpha == doctest::Approx(0.70f) &&
           s_uv.position.x == doctest::Approx(2.0f) && s_uv.uv_offset.x == doctest::Approx(0.10f)));

    const auto sp_sn = InterpolateSpriteCel({{0, 0, 0}, {1, 1}, 1u, false, false, 1u, false},
                                            {{10, 0, 0}, {2, 2}, 2u, true, false, 1u, true}, false, 0.25f);
    std::array<PoseTrack, 1> tracks{
        PoseTrack{.id = 7u, .prev = {{0, 0, 0}}, .curr = {{20, 0, 0}}, .skip_motion_interp = true}};
    std::array<PresentedPose, 1> out_p{};
    CHECK((sp_sn.position.x == doctest::Approx(10.0f) && sp_sn.cel_index == 2u && sp_sn.skip_motion_interp &&
           PresentInterpolated(tracks, 0.5, out_p, true)[0].pose.position.x == doctest::Approx(20.0f) &&
           tracks[0].skip_motion_interp));
}

TEST_CASE("interpolation & world_lighting: scrolling UV wrap, skip_motion_interp, and unified shadows") {
    CheckMotionInterpolation();
    SceneEnvironment env{};
    env.sun_direction = {0.8f, 0.5f, 0.2f};
    env.sun_color = {1, 0.96f, 0.88f, 1};
    env.ambient_color = {0.45f, 0.50f, 0.58f, 1};
    env.hd_lighting = true;
    const auto bal = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    const auto cls = MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp);

    auto c_env = env;
    c_env.hd_lighting = false;
    c_env.weather_kind = static_cast<u8>(WeatherPreset::Storm);
    c_env.weather_intensity = 1.0f;
    const auto c_atmo = ResolveWeatherAtmosphere(c_env, cls);
    CHECK((c_atmo.wetness == doctest::Approx(0.0f) && c_atmo.fog_density == doctest::Approx(0.0f) &&
           c_atmo.water_ripple_strength == doctest::Approx(0.0f)));

    auto s_env = env;
    s_env.weather_kind = static_cast<u8>(WeatherPreset::Storm);
    s_env.weather_intensity = 1.0f;
    const auto clr_a = ResolveWeatherAtmosphere(env, bal);
    const auto stm_a = ResolveWeatherAtmosphere(s_env, bal);
    CHECK((stm_a.wetness > 0.7f && stm_a.overcast > 0.5f && stm_a.fog_density > clr_a.fog_density &&
           stm_a.water_ripple_strength > clr_a.water_ripple_strength));

    VisualFxSystem fx{};
    WeatherParticlePool pool{};
    const auto clr_l = BuildWorldLightingState(env, bal, fx, pool, {320, 240}, 1.5f);
    const auto stm_l = BuildWorldLightingState(s_env, bal, fx, pool, {320, 240}, 1.5f);
    const auto diorama = MakeHd2dPostPreset(Hd2dPresetId::Diorama);
    const auto day = BuildWorldLightingState(env, diorama, fx, pool, {320, 240}, 1.5f);
    CHECK((day.sun_color.r > clr_l.sun_color.r && day.sun_color.b < clr_l.sun_color.b &&
           day.ambient_color.r > clr_l.ambient_color.r && day.ambient_color.b < clr_l.ambient_color.b));
    auto room = env;
    room.interior = true;
    const auto sheltered = BuildWorldLightingState(room, diorama, fx, pool, {320, 240}, 1.5f);
    CHECK((sheltered.sun_color == clr_l.sun_color && sheltered.ambient_color == clr_l.ambient_color));
    const auto sun_sh = SolveCharacterShadow({160, 120}, 12, 28, clr_l);
    const auto stm_sh = SolveCharacterShadow({160, 120}, 12, 28, stm_l);
    CHECK((sun_sh.cast_dir_2d.x < -0.5f && sun_sh.cast_opacity > stm_sh.cast_opacity && stm_sh.contact_opacity > 0.1f));

    REQUIRE(fx.SubmitLocalLight({.position = {120, 120, 0},
                                 .radius = 96,
                                 .linear_color = {1, 0.75f, 0.35f},
                                 .intensity = 2.0f,
                                 .source_id = 77u,
                                 .active = true}));
    REQUIRE(fx.SubmitShadowCaster({.anchor_pos = {160, 108, 0},
                                   .foot_pos = {160, 120, 0},
                                   .radius = 12,
                                   .height = 28,
                                   .opacity = 1.0f,
                                   .entity_id = 1u,
                                   .active = true}));
    const auto loc_l = BuildWorldLightingState(env, bal, fx, pool, {320, 240}, 2.0f);
    const auto loc_sh = SolveCharacterShadow({160, 120}, 12, 28, loc_l);
    const auto uni = BuildUnifiedSceneHdUniforms(loc_l, true);
    CHECK((loc_l.local_light_count == 1u && loc_sh.cast_dir_2d.x > 0.2f && loc_sh.has_secondary &&
           uni.ambient_hd.w == doctest::Approx(1.0f) && uni.sun_emissive.w > 1.0f && uni.gi_sky_ground.w > 0.5f &&
           uni.local_pos_rad[0].w > 0.0f &&
           uni.local_col_int[0].w == doctest::Approx(2.0f * bal.light_intensity_scale)));

    Scene sc;
    sc.AppendFxGeometry(fx, pool, {320, 240}, &loc_l);
    CHECK(sc.quad_vertices.size() >= 12u);
}

constexpr u32 kCaptureWidth = 160u;
constexpr u32 kCaptureHeight = 120u;

DecodedImage CaptureFrame(Renderer& r, const fixtures::TemporaryDirectory& tmp, StrView name,
                          const RenderFrameOutput& frame, const HostBridge* bridge = nullptr) {
    const auto path = tmp.Path() / Str{name};
    REQUIRE(r.Draw(frame, kCaptureWidth, kCaptureHeight, PathToUtf8(path).c_str(), bridge));
    const auto bytes = fixtures::ReadHostFile(path);
    REQUIRE_FALSE(bytes.empty());
    auto image = DecodeImage(bytes);
    REQUIRE(image.has_value());
    REQUIRE((image->width == kCaptureWidth && image->height == kCaptureHeight));
    return std::move(*image);
}

DecodedImage CaptureFrame(Renderer& r, const fixtures::TemporaryDirectory& tmp, StrView name,
                          const RenderFrameOutput& frame, const Hd2dPostConfig& post) {
    r.SetPostConfig(post);
    return CaptureFrame(r, tmp, name, frame);
}

i32 PixelRgbSum(const DecodedImage& img, u32 x, u32 y) {
    const usize off = (static_cast<usize>(y) * img.width + x) * 4u;
    return static_cast<i32>(img.rgba8[off]) + static_cast<i32>(img.rgba8[off + 1u]) +
           static_cast<i32>(img.rgba8[off + 2u]);
}

RenderFrameOutput MakeMatteWallFrame() {
    RenderFrameOutput frame{};
    frame.camera = MakeCam();
    frame.environment.hd_lighting = true;
    frame.environment.ambient_color = {0.40f, 0.40f, 0.40f, 1.0f};
    frame.environment.sun_color = {};
    frame.textures.push_back(
        {.id = 1u, .width = 1u, .height = 1u, .rgba8 = std::vector<byte>(4, byte{255}), .revision = 1u});
    SceneMesh& plane = frame.world_meshes.emplace_back();
    plane.texture_id = 1u;
    constexpr Vec4 kGrey{0.65f, 0.65f, 0.65f, 1.0f};
    constexpr Vec3 kNormal{0.0f, 0.0f, 1.0f};
    plane.vertices = {{{-6, -6, 0}, {}, kGrey, kNormal},
                      {{6, -6, 0}, {}, kGrey, kNormal},
                      {{6, 6, 0}, {}, kGrey, kNormal},
                      {{-6, 6, 0}, {}, kGrey, kNormal}};
    plane.indices = {0, 1, 2, 0, 2, 3};
    return frame;
}

TEST_CASE("world_scene: grounded cutout feet meet the floor behind near walls and ahead of far walls") {
    constexpr UVec2 kViewport{1280u, 720u};
    constexpr Vec3 kFoot{2, 1, -3};
    constexpr f32 kDistance = 8.0f;
    constexpr f32 kFarPlane = 100.0f;
    constexpr f32 kFarWallScale = 1.5f;
    constexpr Vec2 kPivot{0.5f, 0.75f};
    constexpr f32 kUnderhang = 2.0f * (1.0f - kPivot.y);
    constexpr usize kWallVertices = 3u * 3u;
    constexpr usize kBottomRight = kWallVertices + 2u;
    for (const f32 pitch : {-0.4f, -1.0f}) {
        for (const f32 yaw : {0.0f, 1.5f}) {
            RenderFrameOutput frame{};
            frame.environment.hd_lighting = true;
            frame.camera = MakeCam(kDistance, 0.5f, kFarPlane, kFoot);
            frame.camera.angles = {pitch, 0.0f, yaw};
            const auto cam = BuildWorldCameraBasis(frame.camera, kViewport);
            SceneSprite sprite{};
            sprite.position = kFoot;
            sprite.size = {2, 2};
            sprite.pivot = kPivot;
            sprite.depth_write = true;
            sprite.mirror = true;
            frame.world_sprites.push_back(sprite);
            auto& meta = frame.draw_meta.emplace_back();
            meta.render_class = kDrawMetaRenderClassActor;
            meta.support_y = kFoot.y;
            meta.flags = contract::kDrawMetaFlagGrounded;

            // Intersect the bottom-right ray with three surfaces independently of the depth projection.
            const auto ray = kFoot + cam.right - cam.up * kUnderhang - cam.eye;
            const auto floor = cam.eye + ray * ((kFoot.y - cam.eye.y) / ray.y);
            const auto wall = [&](Vec3 point, Vec3 up) {
                auto& mesh = frame.world_meshes.emplace_back();
                mesh.vertices = {{{point}}, {{point + cam.right}}, {{point + up}}};
            };
            wall(floor, {cam.forward.x, 0.0f, cam.forward.z});
            wall(cam.eye + ray * 0.5f, {0, 1, 0});
            wall(cam.eye + ray * kFarWallScale, {0, 1, 0});
            Scene scene;
            AppendWorldGeometry(scene, frame, kViewport, {});
            REQUIRE(scene.vertices.size() == 15u);
            const auto& foot = scene.vertices[kBottomRight].position;
            const auto& plane = scene.vertices[0].position;
            CHECK(foot.x == doctest::Approx(plane.x));
            CHECK(foot.y == doctest::Approx(plane.y));
            CHECK(foot.z == doctest::Approx(plane.z));
            CHECK(foot.z > scene.vertices[3].position.z);
            CHECK(foot.z < scene.vertices[6].position.z);
            CHECK(foot.z < scene.projected_sprites.front().sort_depth);

            meta.flags = 0u;
            Scene control;
            AppendWorldGeometry(control, frame, kViewport, {});
            CHECK(scene.projected_sprites.front().sort_depth == control.projected_sprites.front().sort_depth);
            CHECK(control.vertices[kBottomRight].position.z > plane.z);
            CHECK(scene.batches.back().depth_write);
            CHECK(scene.batches.back().depth_test);
            for (usize i = kWallVertices; i < scene.vertices.size(); ++i) {
                const auto& v = scene.vertices[i];
                const auto& ref = control.vertices[i];
                CHECK(v.position.x == ref.position.x);
                CHECK(v.position.y == ref.position.y);
                CHECK(v.texel == ref.texel);
                CHECK(v.color == ref.color);
            }
        }
    }

    // A mirrored two-column cutout crosses the floor. Only the opaque half may replace floor pixels.
    Renderer renderer;
    if (!renderer.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;
    const fixtures::TemporaryDirectory tmp;
    auto frame = MakeMatteWallFrame();
    frame.environment.hd_lighting = true;
    frame.camera.angles.x = -0.5f;
    for (auto& vertex : frame.world_meshes.front().vertices)
        vertex.position = {vertex.position.x, 0.0f, -vertex.position.y};
    constexpr byte kWhite{255};
    constexpr usize kRgbaStride = 4u;
    auto& mask = frame.textures.emplace_back(MakeSolidTexture(2u, 1u, kWhite));
    for (usize i = kRgbaStride - 1u; i < mask.rgba8.size(); i += mask.width * kRgbaStride) mask.rgba8[i] = byte{};
    auto& sprite = frame.world_sprites.emplace_back();
    sprite.size = {2, 2};
    sprite.pivot = kPivot;
    sprite.texture_id = mask.id;
    sprite.mirror = true;
    sprite.depth_write = true;
    auto& meta = frame.draw_meta.emplace_back();
    meta.render_class = kDrawMetaRenderClassActor;
    meta.draw_id = mask.id;
    const auto control = CaptureFrame(renderer, tmp, "flat.png", frame);
    meta.flags = contract::kDrawMetaFlagGrounded;
    HostBridge bridge;
    bridge.perf.vanilla_mode = true;
    const auto locked = CaptureFrame(renderer, tmp, "locked.png", frame, &bridge);
    CHECK(locked.rgba8 == control.rgba8);
    const auto feet = CaptureFrame(renderer, tmp, "feet.png", frame);
    constexpr u32 kRow = kCaptureHeight / 2u + 2u;
    constexpr u32 kOpaque = kCaptureWidth / 2u - 4u;
    constexpr u32 kClear = kCaptureWidth / 2u + 4u;
    CHECK(PixelRgbSum(feet, kOpaque, kRow) > PixelRgbSum(control, kOpaque, kRow));
    CHECK(PixelRgbSum(feet, kClear, kRow) == PixelRgbSum(control, kClear, kRow));

    frame.environment.hd_lighting = false;
    const auto native = CaptureFrame(renderer, tmp, "native.png", frame);
    meta.flags = 0u;
    CHECK(native.rgba8 == CaptureFrame(renderer, tmp, "native_flat.png", frame).rgba8);
}

void CheckWallViewDirection(Renderer& r, const fixtures::TemporaryDirectory& tmp, Hd2dPostConfig post) {
    // Rotating the camera and a matte wall together must preserve its ambient response without local lights.
    auto frame = MakeMatteWallFrame();
    post.pbr_shading = EffectIntensity::Strong;
    const auto front = CaptureFrame(r, tmp, "front.png", frame, post);
    auto& wall = frame.world_meshes.front();
    for (auto& vertex : wall.vertices) {
        vertex.position = {0.0f, vertex.position.y, -vertex.position.x};
        vertex.normal = {1.0f, 0.0f, 0.0f};
    }
    frame.camera.angles.z = core::math::kHalfPi;
    const auto side = CaptureFrame(r, tmp, "side.png", frame);
    const auto front_rgb = PixelRgbSum(front, 80, 60);
    const auto side_rgb = PixelRgbSum(side, 80, 60);
    CHECK(front_rgb > 0);
    CHECK(std::abs(front_rgb - side_rgb) <= 3);

    HostBridge bridge{};
    bridge.retained_meshes.emplace(43u, std::move(wall));
    frame.world_meshes.clear();
    frame.retained_mesh_draws.push_back({.mesh_handle = 43u});
    const auto retained_side = CaptureFrame(r, tmp, "retained_side.png", frame, &bridge);
    CHECK(PixelRgbSum(retained_side, 80, 60) == side_rgb);
}

void CheckSampledSpellCues(Renderer& renderer) {
    auto frame = MakeMatteWallFrame();
    constexpr u32 kSampleFlags = ENGINE_VFX_CUE_FLAG_SAMPLED | ENGINE_VFX_CUE_FLAG_HAS_LIGHT;
    constexpr u32 kLastSample = kSampleFlags | ENGINE_VFX_CUE_SAMPLE_MASK;
    const VfxCue cue{
        .kind = 1u,
        .motif_id = static_cast<u32>(CombatMotifId::WardBarrier),
        .x = kCaptureWidth * 0.5f,
        .y = kCaptureHeight * 0.5f,
        .z = 1.0f,
        .target_x = 0.0f,
        .target_y = 0.0f,
        .target_z = 0.0f,
        .intensity = 1.0f,
        .scale = 1.0f,
        .flags = kLastSample,
    };
    frame.vfx_cues = {cue, cue};
    const auto draw = [&] { REQUIRE(renderer.Draw(frame, kCaptureWidth, kCaptureHeight)); };
    auto& pool = renderer.WeatherParticles();
    const auto initial = pool.ActiveCount();
    draw();
    const auto count = pool.ActiveCount() - initial;
    REQUIRE(count > 0u);
    const auto pulses = renderer.VisualFx().ActiveImpactPulseCount();
    // Interpolation may move the anchors between repeated presentations.
    frame.vfx_cues[0].x += 1.0f;
    draw();
    CHECK(pool.ActiveCount() == initial + count);
    CHECK(renderer.VisualFx().ActiveImpactPulseCount() == pulses);
    frame.vfx_cues.resize(1u);
    frame.vfx_cues[0].flags = kSampleFlags;
    draw();
    CHECK(pool.ActiveCount() == initial + count + count / 2u);
    frame.vfx_cues[0].flags = ENGINE_VFX_CUE_FLAG_HAS_LIGHT;
    draw();
    CHECK(pool.ActiveCount() == initial + count / 2u);
    draw();
    CHECK(pool.ActiveCount() == initial + count);
}

TEST_CASE("lighting: world receivers respond to distance and reproduce projected spell lighting") {
    Renderer r;
    if (!r.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;
    if (r.Caps().is_software_rasterizer || !rhi::HasHdrTargetSupport(r.Caps()) || !r.Caps().supports_depth_mrt) return;
    const fixtures::TemporaryDirectory tmp;
    auto post = MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp);
    post.cas.enabled = false;
    post.modern_lighting = true;
    post.light_intensity_scale = 1.0f;
    post.light_reach_scale = 1.0f;
    r.SetPostConfig(post);
    auto frame = MakeMatteWallFrame();
    auto& plane = frame.world_meshes.front();
    const auto unlit = CaptureFrame(r, tmp, "off.png", frame);
    frame.local_lights = {{80, 60, 9, 48, 1, 0.25f, 0, 0.65f, 1, ENGINE_LIGHT_FLAG_VIEW_DEPTH}};
    const auto projected = CaptureFrame(r, tmp, "projected.png", frame);
    for (auto& vertex : plane.vertices) vertex.position.z = -6.0f;
    const auto far = CaptureFrame(r, tmp, "far.png", frame);
    for (auto& vertex : plane.vertices) vertex.position.z = 0.0f;
    const auto cam = BuildWorldCameraBasis(frame.camera, {kCaptureWidth, kCaptureHeight});
    const f32 radius = 48.0f * 9.0f / (cam.half_focal_y * kCaptureHeight);
    frame.local_lights = {{0, 0, 1, radius, 1, 0.25f, 0, 0.65f, 1, ENGINE_LIGHT_FLAG_WORLD_SPACE}};
    const auto world = CaptureFrame(r, tmp, "world.png", frame);
    const auto center = [](const DecodedImage& img) { return PixelRgbSum(img, 80, 60); };
    CHECK(center(projected) > center(unlit) + 15);
    CHECK(center(far) == center(unlit));
    CHECK(center(world) == center(projected));
    CHECK(PixelRgbSum(world, 126, 60) == PixelRgbSum(unlit, 126, 60));
    constexpr usize kCenter = (60u * kCaptureWidth + 80u) * 4u;
    CHECK(world.rgba8[kCenter] > world.rgba8[kCenter + 1]);
    CHECK(world.rgba8[kCenter + 1] > world.rgba8[kCenter + 2]);
    CHECK(world.rgba8[kCenter + 2] == unlit.rgba8[kCenter + 2]);

    // The source center can cross a clip plane before the illuminated volume.
    const auto lamp = frame.local_lights.front();
    for (f32 depth : {cam.near_plane - 0.25f, cam.far_plane + 0.25f, cam.far_plane + 2.0f}) {
        frame.local_lights.front().z = cam.eye.z - depth;
        frame.local_lights.front().radius = 1.0f;
        (void)CaptureFrame(r, tmp, "light_clip.png", frame);
        CHECK(r.ActiveWorldLighting().local_light_count == (depth < cam.far_plane + 1.0f ? 1u : 0u));
    }
    frame.local_lights.front() = lamp;

    // The retained vertex pipeline supplies the world position directly.
    HostBridge bridge{};
    bridge.retained_meshes.emplace(42u, plane);
    frame.world_meshes.clear();
    frame.retained_mesh_draws.push_back({.mesh_handle = 42u});
    const auto retained = CaptureFrame(r, tmp, "retained.png", frame, &bridge);
    CHECK(center(retained) == center(world));
    frame.camera.target.x = 2.0f;
    const auto panned = CaptureFrame(r, tmp, "pan.png", frame, &bridge);
    CHECK(PixelRgbSum(panned, 54, 60) > center(panned));
    frame.local_lights.resize(kMaxUnifiedLocalLights + 1, frame.local_lights.front());
    const auto crowded = CaptureFrame(r, tmp, "crowded.png", frame, &bridge);
    CHECK(r.ActiveWorldLighting().local_light_count == kMaxUnifiedLocalLights);
    CHECK(PixelRgbSum(crowded, 54, 60) > PixelRgbSum(panned, 54, 60));
    CHECK(crowded.rgba8[(60u * kCaptureWidth + 54u) * 4u] < byte{255});

    frame.environment.hd_lighting = false;
    r.SetPostConfig(MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp));
    const auto vanilla = CaptureFrame(r, tmp, "vanilla.png", frame, &bridge);
    CHECK(r.ActiveWorldLighting().local_light_count == 0u);
    frame.local_lights.clear();
    const auto control = CaptureFrame(r, tmp, "control.png", frame, &bridge);
    CHECK(std::ranges::equal(vanilla.rgba8, control.rgba8));

    CheckWallViewDirection(r, tmp, post);
    CheckSampledSpellCues(r);
}

TEST_CASE("renderer: actor_bloom_isolation_zero_character_bloom_and_visible_emitter_bloom") {
    Renderer r;
    if (!r.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;
    if (r.Caps().is_software_rasterizer || !rhi::HasHdrTargetSupport(r.Caps()) || !r.Caps().supports_depth_mrt) return;

    RenderFrameOutput frame{};
    frame.camera = MakeCam(10.0f, 0.1f, 100.0f);
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    frame.environment.hd_lighting = true;
    frame.environment.ambient_color = {1.0f, 1.0f, 1.0f, 1.0f};
    frame.environment.sun_color = {1.0f, 1.0f, 1.0f, 1.0f};

    SceneTexture white_tex{};
    white_tex.id = 1u;
    white_tex.width = 4u;
    white_tex.height = 4u;
    white_tex.revision = 1u;
    white_tex.rgba8.assign(4u * 4u * 4u, byte{255u});
    frame.textures.push_back(white_tex);

    // Bright white actor sprite on the left half ([16..56] x [36..84]).
    SceneSprite actor{};
    actor.world_space = false;
    actor.position = {0.10f, 0.30f, 0.0f};
    actor.size = {0.25f, 0.40f};
    actor.pivot = {0.0f, 0.0f};
    actor.uv_min = {0.0f, 0.0f};
    actor.uv_max = {1.0f, 1.0f};
    actor.color = {1.0f, 1.0f, 1.0f, 1.0f};
    actor.texture_id = 1u;
    actor.layer = 2u;
    actor.blend = BlendMode::Alpha;
    frame.world_sprites.push_back(actor);

    // Bright over-1.0 terrain emitter quad on the right half ([96..136] x [36..84]).
    frame.quads.push_back({.x = 0.60f,
                           .y = 0.30f,
                           .w = 0.25f,
                           .h = 0.40f,
                           .rgba = {2.5f, 2.5f, 2.5f, 1.0f},
                           .layer = 1u,
                           .blend = BlendMode::Alpha});

    const fixtures::TemporaryDirectory tmp;
    const auto render_and_decode = [&](bool enable_bloom, StrView name) -> DecodedImage {
        auto post = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
        post.bloom.enabled = enable_bloom;
        post.bloom.threshold_ev = 0.0f;
        post.bloom.intensity = 0.85f;
        post.bloom.scatter = 0.75f;
        post.vignette.enabled = false;
        post.tonemap.mode = Hd2dTonemapMode::Agx;
        post.tonemap.exposure_ev = 0.0f;
        r.SetPostConfig(post);
        return CaptureFrame(r, tmp, name, frame);
    };

    const DecodedImage with_bloom = render_and_decode(true, "bloom_on.png");
    const DecodedImage without_bloom = render_and_decode(false, "bloom_off.png");

    // 1. Actor center receives strictly zero additive bloom.
    const int actor_on = PixelRgbSum(with_bloom, 36u, 60u);
    const int actor_off = PixelRgbSum(without_bloom, 36u, 60u);
    CHECK(actor_on > 300);
    CHECK(std::abs(actor_on - actor_off) <= 3);

    // 2. Dark sky immediately beside the bright white actor has strictly zero bloom halo.
    const int actor_halo_on = PixelRgbSum(with_bloom, 12u, 60u);
    const int actor_halo_off = PixelRgbSum(without_bloom, 12u, 60u);
    CHECK(actor_halo_on == actor_halo_off);

    // 3. Dark sky immediately beside the bright terrain emitter blooms visibly.
    const int emitter_halo_on = PixelRgbSum(with_bloom, 140u, 60u);
    const int emitter_halo_off = PixelRgbSum(without_bloom, 140u, 60u);
    CHECK(emitter_halo_on > emitter_halo_off + 24);
}

TEST_CASE("renderer: bloom redistributes linear light without lifting black or changing a uniform field") {
    Renderer r;
    if (!r.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;
    if (r.Caps().is_software_rasterizer || !r.Caps().supports_hdr_float || !r.Caps().supports_depth_mrt) return;
    RenderFrameOutput frame{};
    frame.camera = MakeCam();
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    frame.environment.hd_lighting = true;
    frame.environment.ambient_color = {1.0f, 1.0f, 1.0f, 1.0f};
    frame.quads.push_back({
        .x = 0.0f,
        .y = 0.0f,
        .w = 1.0f,
        .h = 1.0f,
        .rgba = {0.65f, 0.65f, 0.65f, 1.0f},
        .layer = 1u,
        .blend = BlendMode::Alpha,
    });
    const fixtures::TemporaryDirectory tmp;
    auto post = MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp);
    post.cas.enabled = false;
    post.tonemap.mode = Hd2dTonemapMode::None;
    post.bloom.threshold_ev = -3.0f;
    const auto render = [&](bool enabled, f32 gain, StrView name) {
        post.bloom.enabled = enabled;
        post.bloom.intensity = gain;
        r.SetPostConfig(post);
        return CaptureFrame(r, tmp, name, frame);
    };
    constexpr f32 kGain = 0.5f;
    const auto uniform = render(false, 0.0f, "flat.png");
    const auto blurred = render(true, kGain, "flat_bloom.png");
    CHECK(PixelRgbSum(uniform, 80u, 60u) > 300);
    CHECK((blurred.rgba8 == uniform.rgba8));
    auto& emitter = frame.quads.front();
    emitter.x = 0.45f;
    emitter.y = 0.45f;
    emitter.w = 0.10f;
    emitter.h = 0.10f;
    const auto reference = render(false, 0.0f, "spot.png");
    CHECK((render(true, 0.0f, "zero_gain.png").rgba8 == reference.rgba8));
    const auto spread = render(true, kGain, "spot_bloom.png");
    CHECK(PixelRgbSum(spread, 80u, 60u) < PixelRgbSum(reference, 80u, 60u));
    CHECK(PixelRgbSum(spread, 70u, 60u) > 0);
    CHECK(PixelRgbSum(spread, 0u, 0u) == 0);
    const auto energy = [](const DecodedImage& image) {
        double sum = 0.0;
        for (usize i = 0u; i < image.rgba8.size(); ++i) {
            if (i % 4u != 3u) sum += core::SrgbToLinear(static_cast<f32>(image.rgba8[i]) / 255.0f);
        }
        return sum;
    };
    CHECK(energy(spread) == doctest::Approx(energy(reference)).epsilon(0.01));
}

struct ShadowScene {
    Renderer r;
    RenderFrameOutput frame{};
    Hd2dPostConfig off_cfg = MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp);
    Hd2dPostConfig sh_cfg{};
    const fixtures::TemporaryDirectory tmp;

    bool Open() {
        if (!r.Open(nullptr, nullptr, PresentationFilter::Nearest)) return false;
        if (r.Caps().is_software_rasterizer || !rhi::HasHdrTargetSupport(r.Caps()) || !r.Caps().supports_depth_mrt)
            return false;
        frame.camera = MakeCam(10.0f, 0.1f, 100.0f);
        frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
        frame.environment.hd_lighting = false;
        frame.environment.interior = true;
        frame.environment.ambient_color = {1.0f, 1.0f, 1.0f, 1.0f};
        frame.environment.sun_color = {0.0f, 0.0f, 0.0f, 0.0f};

        frame.textures.push_back(MakeSolidTexture(1u, 1u, byte{255}, 4u));

        off_cfg.modern_shadows = false;
        off_cfg.modern_lighting = false;
        off_cfg.bloom.enabled = false;
        off_cfg.diorama_details = false;
        off_cfg.vignette.enabled = false;
        off_cfg.tonemap.mode = Hd2dTonemapMode::None;

        sh_cfg = off_cfg;
        sh_cfg.modern_shadows = true;
        sh_cfg.hide_painted_shadows = true;
        sh_cfg.shadow_strength_scale = 1.0f;
        sh_cfg.base_light_scale = 1.0f;

        return true;
    }

    void AddMesh(f32 half_width, f32 bottom, f32 top, u32 layer, u8 kind, u8 flags) {
        SceneMesh mesh{};
        mesh.texture_id = 1u;
        mesh.layer = layer;
        mesh.depth_test = false;
        mesh.depth_write = false;
        const Vec4 tint{0.6f, 0.6f, 0.6f, 1.0f};
        mesh.vertices = {
            {{-half_width, top, 0}, {0, 0}, tint, {0, 1, 0}},
            {{half_width, top, 0}, {1, 0}, tint, {0, 1, 0}},
            {{-half_width, bottom, 0}, {0, 1}, tint, {0, 1, 0}},
            {{half_width, bottom, 0}, {1, 1}, tint, {0, 1, 0}},
        };
        mesh.indices = {0u, 1u, 2u, 2u, 1u, 3u};
        frame.world_meshes.push_back(mesh);
        contract::DrawMeta meta{};
        meta.struct_size = sizeof(meta);
        meta.draw_id = (1ULL << 61u) | layer;
        meta.render_class = kind;
        meta.flags = flags;
        meta.support_y = 0.60f;
        frame.draw_meta.push_back(meta);
    }
};

TEST_CASE_FIXTURE(ShadowScene, "renderer: isolated_modern_shadows_indoor_boot_contact_and_unchanged_background") {
    if (!Open()) return;
    // Uniform indoor floor/wall background across full screen at depth 0.5.
    frame.quads.push_back({.x = 0.0f,
                           .y = 0.0f,
                           .w = 1.0f,
                           .h = 1.0f,
                           .rgba = {0.55f, 0.55f, 0.55f, 1.0f},
                           .depth = 0.5f,
                           .layer = 1u,
                           .blend = BlendMode::Alpha});

    // Grounded actor sprite on left half ([32..48] x [36..72]).
    SceneSprite actor{};
    actor.world_space = false;
    actor.position = {0.20f, 0.30f, 0.5f};
    actor.size = {0.10f, 0.30f};
    actor.pivot = {0.0f, 0.0f};
    actor.uv_min = {0.0f, 0.0f};
    actor.uv_max = {1.0f, 1.0f};
    actor.color = {0.85f, 0.85f, 0.85f, 1.0f};
    actor.texture_id = 1u;
    actor.layer = 2u;
    actor.blend = BlendMode::Alpha;
    frame.world_sprites.push_back(actor);

    const DecodedImage img_off = CaptureFrame(r, tmp, "shadows_off.png", frame, off_cfg);
    const DecodedImage img_on = CaptureFrame(r, tmp, "shadows_on.png", frame, sh_cfg);

    // Floor immediately below the grounded actor's boots (x=40, y=74) is visibly darkened.
    const i32 boot_off = PixelRgbSum(img_off, 40u, 74u);
    const i32 boot_on = PixelRgbSum(img_on, 40u, 74u);
    CHECK(boot_on + 12 < boot_off);

    // Unlit background wall far from the actor (x=136, y=60) retains original brightness.
    const i32 bg_off = PixelRgbSum(img_off, 136u, 60u);
    const i32 bg_on = PixelRgbSum(img_on, 136u, 60u);
    CHECK(std::abs(bg_on - bg_off) <= 4);
}

TEST_CASE_FIXTURE(ShadowScene, "renderer: world capsules follow the camera and yield to the matching sprite") {
    if (!Open()) return;
    AddMesh(12.0f, -10.0f, 10.0f, 1u, ENGINE_RENDER_CLASS_TERRAIN, contract::kDrawMetaFlagShadowReceiver);
    sh_cfg.contact_shadows = EffectIntensity::Strong;
    const auto capture = [&] { return CaptureFrame(r, tmp, "capsule.png", frame, sh_cfg); };
    const auto floor = capture();
    constexpr u32 kWorld = ENGINE_SHADOW_CASTER_FLAG_GROUNDED | ENGINE_SHADOW_CASTER_FLAG_WORLD_SPACE;
    constexpr u64 kOwner = 42u;
    frame.shadow_casters.push_back({kOwner, 0, 0, 0, 1, 2, 1, kWorld});
    const auto center = capture();
    CHECK(PixelRgbSum(center, 80, 60) < PixelRgbSum(floor, 80, 60));
    frame.camera.target.x = 2.0f;
    const auto pan = capture();
    CHECK(PixelRgbSum(pan, 61, 60) < PixelRgbSum(center, 61, 60));
    CHECK(PixelRgbSum(pan, 80, 60) == PixelRgbSum(floor, 80, 60));
    frame.shadow_casters.front().z = frame.camera.distance;
    CHECK(capture().rgba8 == floor.rgba8);

    // Untagged casters stay in pixels even after the camera moves.
    frame.shadow_casters.front() = {kOwner, 80, 60, 0, 10, 20, 1, ENGINE_SHADOW_CASTER_FLAG_GROUNDED};
    const auto screen = capture();
    frame.camera.target.x = 0;
    CHECK(screen.rgba8 == capture().rgba8);
    CHECK(PixelRgbSum(screen, 80, 60) < PixelRgbSum(floor, 80, 60));

    SceneSprite actor{};
    actor.world_space = true;
    actor.size = {2, 3};
    actor.pivot = {0.5f, 1};
    actor.uv_max = {1, 1};
    actor.color = {1, 1, 1, 1};
    actor.texture_id = 1u;
    actor.layer = 2u;
    frame.world_sprites.push_back(actor);
    auto& owner = frame.draw_meta.emplace_back();
    owner.struct_size = sizeof(owner);
    owner.draw_id = kOwner;
    owner.render_class = ENGINE_RENDER_CLASS_ACTOR;
    owner.flags = contract::kDrawMetaFlagGrounded;
    frame.shadow_casters.clear();
    const auto sprite = capture();
    frame.shadow_casters.push_back({kOwner, 0, 0, 0, 1, 2, 1, kWorld});
    CHECK(capture().rgba8 == sprite.rgba8);
    frame.shadow_casters.front().entity_id++;
    CHECK(capture().rgba8 != sprite.rgba8);
}

TEST_CASE_FIXTURE(ShadowScene, "renderer: additive crystal layers preserve the authored hue with Diorama on and off") {
    if (!Open() || rhi::ClassifyFeatureTier(r.Caps()) == rhi::FeatureTier::Basic) return;
    frame.environment.hd_lighting = true;
    frame.environment.presentation_phase = static_cast<u8>(PresentationPhase::Field);
    SUBCASE("cave") {
        frame.environment.ambient_color = {0.18f, 0.22f, 0.30f, 1.0f};
    }
    SUBCASE("sunlit prism") {
        frame.environment.interior = false;
        frame.environment.sun_color = {1.0f, 1.0f, 1.0f, 1.0f};
        off_cfg.radiance_cascades = LightingQuality::Medium;
    }
    AddMesh(12.0f, -10.0f, 10.0f, 1u, ENGINE_RENDER_CLASS_TERRAIN, 0u);
    for (auto& v : frame.world_meshes.back().vertices) v.color = {0.055f, 0.055f, 0.055f, 1.0f};
    const auto floor = CaptureFrame(r, tmp, "cave.png", frame, off_cfg);
    constexpr Vec4 kFacet{0.37f, 0.12f, 0.56f, 1.0f};
    constexpr Vec4 kSheen{0.44f, 0.12f, 0.72f, 1.0f};
    constexpr Vec4 kPigment = kFacet + kSheen * 0.25f;
    const auto add_layer = [&](u32 layer, BlendMode blend, Vec4 pigment) {
        AddMesh(4.0f, -4.0f, 4.0f, layer, ENGINE_RENDER_CLASS_EFFECT, 0u);
        auto& mesh = frame.world_meshes.back();
        mesh.blend = blend;
        for (auto& vertex : mesh.vertices) vertex.color = pigment;
    };
    add_layer(2u, BlendMode::Additive, kFacet);
    add_layer(3u, BlendMode::QuarterAdditive, kSheen);
    const auto crystal_hue = [&](bool diorama) {
        auto post = off_cfg;
        post.diorama_details = diorama;
        const auto image = CaptureFrame(r, tmp, diorama ? "crystal_diorama.png" : "crystal.png", frame, post);
        CHECK((r.ActiveWorldLighting().light_flags & kLightFlagPaletteBlend) != 0u);
        const usize mid = (static_cast<usize>(image.height / 2u) * image.width + image.width / 2u) * 4u;
        REQUIRE(mid + 2u < image.rgba8.size());
        const auto red = static_cast<f32>(image.rgba8[mid]);
        const auto green = static_cast<f32>(image.rgba8[mid + 1u]);
        const auto blue = static_cast<f32>(image.rgba8[mid + 2u]);
        REQUIRE(blue > red);
        REQUIRE(red > green);
        CHECK(blue > kPigment.z * 255.0f);
        const f32 hue = 240.0f + 60.0f * (red - green) / (blue - green);
        constexpr f32 kHue = 240.0f + 60.0f * (kPigment.x - kPigment.y) / (kPigment.z - kPigment.y);
        CHECK(std::abs(hue - kHue) <= 2.0f);
        return hue;
    };
    const f32 normal_hue = crystal_hue(false);
    CHECK(std::abs(crystal_hue(true) - normal_hue) <= 2.0f);
    frame.world_meshes.resize(1u);
    frame.draw_meta.resize(1u);
    CHECK((CaptureFrame(r, tmp, "cave_restored.png", frame, off_cfg).rgba8 == floor.rgba8));
    CHECK((r.ActiveWorldLighting().light_flags & kLightFlagPaletteBlend) == 0u);
}

TEST_CASE_FIXTURE(ShadowScene, "renderer: water reflects light and follows the current setting across warps") {
    if (!Open() || rhi::ClassifyFeatureTier(r.Caps()) == rhi::FeatureTier::Basic) return;
    AddMesh(12.0f, -10.0f, 10.0f, 2u, ENGINE_RENDER_CLASS_WATER, contract::kDrawMetaFlagNoBloom);
    constexpr Vec4 kDeepWater{0.10f, 0.28f, 0.36f, 1.0f};
    for (auto& vertex : frame.world_meshes.front().vertices) vertex.color = kDeepWater;
    auto post = off_cfg;
    post.water_effects = EffectIntensity::Balanced;
    const auto lit = CaptureFrame(r, tmp, "water.png", frame, post);
    const auto center = PixelRgbSum(lit, 80u, 60u);
    REQUIRE(center > 0);
    // Uniform dark water has no bank to scatter white foam.
    constexpr i32 kRgbRounding = 3;
    constexpr auto kPaintedSum = static_cast<i32>((kDeepWater.x + kDeepWater.y + kDeepWater.z) * 255.0f);
    CHECK(center <= kPaintedSum + kRgbRounding);

    ++frame.environment.warp_epoch;
    post.water_effects = EffectIntensity::Strong;
    post.diorama_details = true;
    frame.environment.ambient_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const auto dark = CaptureFrame(r, tmp, "water_dark.png", frame, post);
    CHECK(r.ActiveWorldLighting().weather.water_ripple_strength == doctest::Approx(kIntensityStrongScale));
    CHECK(PixelRgbSum(dark, 80u, 60u) == 0);

    frame.environment.ambient_color = {1.0f, 1.0f, 1.0f, 1.0f};
    post.water_effects = EffectIntensity::Balanced;
    post.diorama_details = false;
    const auto restored = CaptureFrame(r, tmp, "water_restored.png", frame, post);
    CHECK(r.ActiveWorldLighting().weather.water_ripple_strength == doctest::Approx(kIntensityBalancedScale));
    CHECK((restored.rgba8 == lit.rgba8));

    post.water_effects = EffectIntensity::Off;
    const auto still = CaptureFrame(r, tmp, "water_off.png", frame, post);
    CHECK((still.rgba8 != lit.rgba8));

    // An unmarked cyan wall must stay dry through a live tier change.
    frame.environment.ambient_color = {0.4f, 0.6f, 0.85f, 1.0f};
    frame.draw_meta.front().render_class = ENGINE_RENDER_CLASS_RAISED_PROP;
    for (auto& vertex : frame.world_meshes.front().vertices) vertex.color = {0.05f, 0.56f, 0.78f, 1.0f};
    const auto wall = CaptureFrame(r, tmp, "cyan_wall.png", frame, post);
    post.water_effects = EffectIntensity::Strong;
    CHECK((wall.rgba8 == CaptureFrame(r, tmp, "cyan_wall_strong.png", frame, post).rgba8));
}

TEST_CASE_FIXTURE(ShadowScene, "renderer: native support casts onto floors and limits contact to grounded actors") {
    if (!Open()) return;
    // Native cell meshes carry one normalized support row. Only an opted-in floor accepts the cast.
    frame.environment.sun_direction = {0.0f, 0.8f, 0.6f};
    frame.environment.sun_color = {1.0f, 1.0f, 1.0f, 1.0f};
    AddMesh(12.0f, -10.0f, 10.0f, 2u, ENGINE_RENDER_CLASS_TERRAIN, contract::kDrawMetaFlagShadowReceiver);
    AddMesh(1.0f, -1.25f, 2.50f, 4u, ENGINE_RENDER_CLASS_ACTOR,
            contract::kDrawMetaFlagScreenSupport | contract::kDrawMetaFlagGrounded);
    const auto floor = CaptureFrame(r, tmp, "mesh_floor.png", frame, sh_cfg);
    // Two floor tiles can have discontinuous painter depths while sharing an edge on screen.
    AddMesh(1.0f, -0.14f, -0.105f, 5u, ENGINE_RENDER_CLASS_TERRAIN, contract::kDrawMetaFlagShadowReceiver);
    for (auto& vertex : frame.world_meshes.back().vertices) vertex.position.z = 9.3f;
    const auto tiled = CaptureFrame(r, tmp, "mesh_tiles.png", frame, sh_cfg);
    CHECK(tiled.rgba8 == floor.rgba8);
    // Move the nearer tile in front of the boots. The hidden support must not cast onto the ridge.
    for (auto& vertex : frame.world_meshes.back().vertices) vertex.position.y = vertex.uv.y * -0.6f;
    const auto ridge = CaptureFrame(r, tmp, "mesh_ridge.png", frame, sh_cfg);
    frame.world_meshes.pop_back();
    frame.draw_meta.pop_back();
    // Contact-only lighting must leave a hovering actor's floor unchanged.
    auto contact_cfg = off_cfg;
    contact_cfg.contact_shadows = EffectIntensity::Strong;
    const auto grounded = CaptureFrame(r, tmp, "mesh_grounded.png", frame, contact_cfg);
    frame.draw_meta[1].flags = contract::kDrawMetaFlagScreenSupport;
    const auto airborne = CaptureFrame(r, tmp, "mesh_airborne.png", frame, contact_cfg);
    frame.draw_meta[1].flags |= contract::kDrawMetaFlagGrounded;
    frame.draw_meta[0].render_class = ENGINE_RENDER_CLASS_WATER;
    const auto water = CaptureFrame(r, tmp, "mesh_water.png", frame, sh_cfg);
    frame.draw_meta[0].render_class = ENGINE_RENDER_CLASS_TERRAIN;
    frame.draw_meta[0].flags = 0u;
    const auto backdrop = CaptureFrame(r, tmp, "mesh_backdrop.png", frame, sh_cfg);
    frame.draw_meta[0].render_class = ENGINE_RENDER_CLASS_RAISED_PROP;
    frame.draw_meta[0].flags = contract::kDrawMetaFlagOccluder;
    const auto wall = CaptureFrame(r, tmp, "mesh_wall.png", frame, sh_cfg);
    i32 strongest = 0;
    i32 contact = 0;
    i32 stray = 0;
    for (u32 y = 73; y < 102; ++y) {
        for (u32 x = 56; x < 104; ++x) {
            const i32 dry = PixelRgbSum(backdrop, x, y);
            strongest = std::max(strongest, dry - PixelRgbSum(floor, x, y));
            contact = std::max(contact, PixelRgbSum(airborne, x, y) - PixelRgbSum(grounded, x, y));
            for (const auto* surface : {&wall, &water, &ridge})
                stray = std::max(stray, std::abs(dry - PixelRgbSum(*surface, x, y)));
        }
    }
    CHECK(strongest > 12);
    CHECK(contact > 12);
    CHECK(stray <= 4);
}

TEST_CASE("renderer: radiance_cascades_wall_occlusion_tonemap_semantics_and_precise_world") {
    Renderer r;
    if (!r.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;
    if (r.Caps().is_software_rasterizer || !rhi::HasHdrTargetSupport(r.Caps()) || !r.Caps().supports_depth_mrt) return;

    const fixtures::TemporaryDirectory tmp;

    const auto render_img = [&](const RenderFrameOutput& f, const Hd2dPostConfig& post, StrView name,
                                const HostBridge* bridge = nullptr) -> DecodedImage {
        r.SetPostConfig(post);
        return CaptureFrame(r, tmp, name, f, bridge);
    };

    // 1. Compute Radiance Cascades: open floor near emitter brightens, depth wall blocks opposite side.
    if (r.Caps().supports_compute) {
        RenderFrameOutput rc_frame{};
        rc_frame.camera = MakeCam(10.0f, 0.1f, 100.0f);
        rc_frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
        rc_frame.environment.hd_lighting = false;
        rc_frame.environment.interior = true;
        // Floor across entire frame at depth 0.8.
        rc_frame.quads.push_back({.x = 0.0f,
                                  .y = 0.0f,
                                  .w = 1.0f,
                                  .h = 1.0f,
                                  .rgba = {0.18f, 0.18f, 0.18f, 1.0f},
                                  .depth = 0.8f,
                                  .layer = 1u});
        // Bright warm emitter at x=[64..80] (0.40..0.50), y=[48..72] (0.40..0.60), depth 0.8.
        rc_frame.quads.push_back({.x = 0.40f,
                                  .y = 0.40f,
                                  .w = 0.10f,
                                  .h = 0.20f,
                                  .rgba = {3.5f, 2.2f, 0.8f, 1.0f},
                                  .depth = 0.8f,
                                  .layer = 1u});
        // Tall vertical depth wall occluder at x=[84..92] (0.525..0.575), depth 0.15 (closer than floor!).
        rc_frame.quads.push_back({.x = 0.525f,
                                  .y = 0.0f,
                                  .w = 0.05f,
                                  .h = 1.0f,
                                  .rgba = {0.18f, 0.18f, 0.18f, 1.0f},
                                  .depth = 0.15f,
                                  .layer = 1u});

        Hd2dPostConfig rc_cfg = MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp);
        rc_cfg.radiance_cascades = LightingQuality::High;
        rc_cfg.light_intensity_scale = 1.0f;
        rc_cfg.light_reach_scale = 1.0f;
        rc_cfg.bloom.enabled = false;
        rc_cfg.vignette.enabled = false;
        rc_cfg.tonemap.mode = Hd2dTonemapMode::None;

        const DecodedImage rc_img = render_img(rc_frame, rc_cfg, "rc_occlusion.png");
        // Open floor 16px left of emitter (x=48, y=60) vs occluded floor 16px right of emitter behind wall (x=96,
        // y=60).
        const i32 open_floor = PixelRgbSum(rc_img, 48u, 60u);
        const i32 occluded_floor = PixelRgbSum(rc_img, 96u, 60u);
        CHECK(open_floor > occluded_floor + 8);
    }

    // 2. Semantic tonemap verification: None, Reinhard, Aces, Agx, PbrNeutral execute cleanly and Agx != Aces.
    {
        RenderFrameOutput tm_frame{};
        tm_frame.camera = MakeCam(10.0f, 0.1f, 100.0f);
        tm_frame.environment.hd_lighting = false;
        tm_frame.quads.push_back(
            {.x = 0.0f, .y = 0.0f, .w = 1.0f, .h = 1.0f, .rgba = {3.2f, 1.6f, 0.5f, 1.0f}, .depth = 0.5f, .layer = 1u});

        Hd2dPostConfig tm_base = MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp);
        tm_base.modern_lighting = false;
        tm_base.bloom.enabled = false;
        tm_base.vignette.enabled = false;
        tm_base.color_grade = 0u;
        tm_base.diorama_details = false;
        tm_base.tonemap.exposure_ev = 0.0f;
        tm_base.tonemap.contrast = 1.0f;
        tm_base.tonemap.saturation = 1.0f;
        // Force HD path via modern_shadows (no actor present -> zero darkening on quad).
        tm_base.modern_shadows = true;

        std::array<DecodedImage, 5> outputs{};
        const std::array<Hd2dTonemapMode, 5> modes{
            Hd2dTonemapMode::None, Hd2dTonemapMode::Reinhard, Hd2dTonemapMode::Aces,
            Hd2dTonemapMode::Agx,  Hd2dTonemapMode::Neutral,
        };
        const std::array<StrView, 5> names{"tm_none.png", "tm_reinhard.png", "tm_aces.png", "tm_agx.png", "tm_pbr.png"};
        for (usize i = 0u; i < modes.size(); ++i) {
            tm_base.tonemap.mode = modes[i];
            outputs[i] = render_img(tm_frame, tm_base, names[i]);
        }
        const usize mid = (static_cast<usize>(60u) * kCaptureWidth + 80u) * 4u;
        const bool agx_differs_from_aces = outputs[2].rgba8[mid] != outputs[3].rgba8[mid] ||
                                           outputs[2].rgba8[mid + 1u] != outputs[3].rgba8[mid + 1u] ||
                                           outputs[2].rgba8[mid + 2u] != outputs[3].rgba8[mid + 2u];
        CHECK(agx_differs_from_aces);

        // All three channels are below the old linear contrast cutoff in a dim mine.
        tm_frame.quads.front().rgba = {0.024f, 0.014f, 0.008f, 1.0f};
        tm_base.tonemap.contrast = MakeHd2dPostPreset(Hd2dPresetId::Hd2dCinematic).tonemap.contrast;
        const auto mine = render_img(tm_frame, tm_base, "tm_mine.png");
        CHECK(mine.rgba8[mid] > mine.rgba8[mid + 1u]);
        CHECK(mine.rgba8[mid + 1u] > mine.rgba8[mid + 2u]);
        CHECK(mine.rgba8[mid + 2u] > byte{0});
    }

    // 3. Zero character bloom still holds with RC + AO + bloom + AgX all enabled.
    {
        RenderFrameOutput zb_frame{};
        zb_frame.camera = MakeCam(10.0f, 0.1f, 100.0f);
        zb_frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
        zb_frame.environment.hd_lighting = true;
        zb_frame.environment.ambient_color = {1.0f, 1.0f, 1.0f, 1.0f};
        zb_frame.environment.sun_color = {1.0f, 1.0f, 1.0f, 1.0f};

        SceneTexture white_tex{};
        white_tex.id = 1u;
        white_tex.width = 4u;
        white_tex.height = 4u;
        white_tex.revision = 1u;
        white_tex.rgba8.assign(4u * 4u * 4u, byte{255u});
        zb_frame.textures.push_back(white_tex);

        SceneSprite actor{};
        actor.world_space = false;
        actor.position = {0.10f, 0.30f, 0.0f};
        actor.size = {0.25f, 0.40f};
        actor.pivot = {0.0f, 0.0f};
        actor.color = {1.0f, 1.0f, 1.0f, 1.0f};
        actor.texture_id = 1u;
        actor.layer = 2u;
        zb_frame.world_sprites.push_back(actor);

        zb_frame.quads.push_back(
            {.x = 0.60f, .y = 0.30f, .w = 0.25f, .h = 0.40f, .rgba = {2.5f, 2.5f, 2.5f, 1.0f}, .layer = 1u});

        Hd2dPostConfig zb_cfg = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
        zb_cfg.radiance_cascades = LightingQuality::Medium;
        zb_cfg.ambient_occlusion = LightingQuality::Medium;
        zb_cfg.tonemap.mode = Hd2dTonemapMode::Agx;
        zb_cfg.bloom.threshold_ev = 0.0f;
        zb_cfg.bloom.intensity = 0.85f;
        zb_cfg.vignette.enabled = false;

        zb_cfg.bloom.enabled = true;
        const DecodedImage zb_on = render_img(zb_frame, zb_cfg, "zb_full_on.png");
        zb_cfg.bloom.enabled = false;
        const DecodedImage zb_off = render_img(zb_frame, zb_cfg, "zb_full_off.png");

        CHECK(PixelRgbSum(zb_on, 12u, 60u) == PixelRgbSum(zb_off, 12u, 60u));
        CHECK(PixelRgbSum(zb_on, 140u, 60u) > PixelRgbSum(zb_off, 140u, 60u) + 20);
    }

    // 4. Both precise_geometry=true and precise_geometry=false retained world pipelines render cleanly.
    {
        HostBridge bridge{};
        SceneMesh mesh{};
        mesh.layer = 1u;
        mesh.vertices = {
            {{-2.0f, -1.0f, 0.0f}, {0.0f, 0.0f}, {0.8f, 0.4f, 0.2f, 1.0f}, {0.0f, 0.0f, 1.0f}},
            {{2.0f, -1.0f, 0.0f}, {1.0f, 0.0f}, {0.2f, 0.8f, 0.4f, 1.0f}, {0.0f, 0.0f, 1.0f}},
            {{0.0f, 2.0f, 0.0f}, {0.5f, 1.0f}, {0.2f, 0.4f, 0.9f, 1.0f}, {0.0f, 0.0f, 1.0f}},
        };
        mesh.indices = {0u, 1u, 2u};
        bridge.retained_meshes.emplace(42u, mesh);

        RenderFrameOutput wm_frame{};
        wm_frame.camera = MakeCam(6.0f, 0.1f, 100.0f);
        wm_frame.environment.hd_lighting = true;
        wm_frame.retained_mesh_draws.push_back(RetainedMeshDrawCmd{.mesh_handle = 42u, .layer = 1u});

        Hd2dPostConfig w_cfg = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
        w_cfg.precise_geometry = true;
        const DecodedImage precise_img = render_img(wm_frame, w_cfg, "world_precise.png", &bridge);
        w_cfg.precise_geometry = false;
        const DecodedImage affine_img = render_img(wm_frame, w_cfg, "world_affine.png", &bridge);
        CHECK(PixelRgbSum(precise_img, 80u, 60u) > 0);
        CHECK(PixelRgbSum(affine_img, 80u, 60u) > 0);
    }
}

TEST_CASE("shadows_v130: overhead smoothness, secondary ramp, temporal smoother, 64 lights, atlas, and wing reveal") {
    static_assert(kMaxUnifiedLocalLights == 64u);
    static_assert(kMaxWeatherParticleLights == 12u);
    static_assert(sizeof(UnifiedSceneHdUniforms) == 2304u);
    static_assert(gfx::kMaxShadowedLocalLights == 8u);
    static_assert(sizeof(gfx::ShadowCascadeHostUniforms) == 480u);
    static_assert(sizeof(gfx::ShadowedLocalLightsUbo) == 256u);
    static_assert(std::is_trivially_destructible_v<ShadowTemporalSmoother>);
    static_assert(std::is_trivially_destructible_v<WidescreenWingRevealTracker>);

    // 1. Overhead-light smoothness (no 180-deg flip) & zero-slope walking reach continuity.
    {
        WorldLightingState l{};
        l.viewport = {320u, 240u};
        l.sun_direction = {0.0f, 1.0f, 0.0f};
        l.sun_color = {0.2f, 0.2f, 0.2f};
        l.sun_intensity = 0.05f;
        l.ambient_color = {0.25f, 0.25f, 0.25f};
        l.shadow_strength = 0.85f;
        l.ao_strength = 0.60f;
        l.shadow_strength_scale = 1.0f;
        l.shadows_enabled = true;
        l.local_light_count = 1u;
        l.local_lights[0] = UnifiedLocalLight{
            .screen_pos = {0.5f, 0.5f, 0.0f},
            .screen_radius = 0.20f,
            .linear_color = {1.0f, 0.85f, 0.6f},
            .intensity = 2.0f,
            .active = true,
        };

        const auto under_lamp = SolveCharacterShadow({160.0f, 120.0f}, 12.0f, 28.0f, l);
        const auto beside_lamp = SolveCharacterShadow({190.0f, 120.0f}, 12.0f, 28.0f, l);
        CHECK(under_lamp.cast_length_px < beside_lamp.cast_length_px * 0.5f);
        CHECK(under_lamp.contact_opacity >= beside_lamp.contact_opacity);

        // Walking across the local light's reach boundary has zero sudden pop-in (C2 Hermite falloff).
        const f32 reach_px = l.local_lights[0].screen_radius * 2.5f * 240.0f;
        const auto just_inside = SolveCharacterShadow({160.0f + reach_px - 2.0f, 120.0f}, 12.0f, 28.0f, l);
        const auto just_outside = SolveCharacterShadow({160.0f + reach_px + 2.0f, 120.0f}, 12.0f, 28.0f, l);
        CHECK(std::abs(just_inside.cast_opacity - just_outside.cast_opacity) < 0.01f);
        CHECK(std::abs(just_inside.cast_length_px - just_outside.cast_length_px) < 0.5f);

        // A lamp between the camera and the foot projects above it on screen.
        // The floor shadow still points away from its base, at either height.
        l.sun_intensity = 0.0f;
        l.light_camera = {{0.0f, 6.0f, 8.0f, 1.0f},
                          {1.0f, 0.0f, 0.0f, 0.5f},
                          {0.0f, 0.8f, -0.6f, 0.5f},
                          {0.0f, -0.6f, -0.8f, 100.0f}};
        auto& lamp = l.local_lights[0];
        lamp.screen_pos = {0.44f, 0.48f, 0.9f};
        lamp.world_pos_rad = {-1.0f, 1.0f, 1.0f, 4.0f};
        constexpr f32 kGroundDepth = (1.0f - 1.0f / 10.0f) / (1.0f - 1.0f / 100.0f);
        const auto cast = [&] { return SolveCharacterShadow({160.0f, 120.0f}, 12.0f, 28.0f, l, kGroundDepth); };
        const auto near_cast = cast();
        CHECK(near_cast.cast_dir_2d.x > 0.0f);
        CHECK(near_cast.cast_dir_2d.y < 0.0f);
        lamp.world_pos_rad.y = 3.0f;
        lamp.screen_pos.y = 0.38f;
        const auto high_cast = cast();
        CHECK(high_cast.cast_dir_2d.x == doctest::Approx(near_cast.cast_dir_2d.x));
        CHECK(high_cast.cast_dir_2d.y == doctest::Approx(near_cast.cast_dir_2d.y));
        CHECK(high_cast.cast_opacity < near_cast.cast_opacity);
        l.light_camera = {{0.0f, 6.0f, -8.0f, 1.0f},
                          {-1.0f, 0.0f, 0.0f, 0.5f},
                          {0.0f, 0.8f, 0.6f, 0.5f},
                          {0.0f, -0.6f, 0.8f, 100.0f}};
        const auto reversed = cast();
        CHECK(reversed.cast_dir_2d.x == doctest::Approx(-high_cast.cast_dir_2d.x));
        CHECK(reversed.cast_dir_2d.y == doctest::Approx(-high_cast.cast_dir_2d.y));
        CHECK(reversed.cast_opacity == doctest::Approx(high_cast.cast_opacity));
    }

    // 2. Smooth secondary shadow ramp across opposing_ratio [0.15, 0.40].
    {
        WorldLightingState l{};
        l.viewport = {320u, 240u};
        l.sun_direction = {0.8f, 0.6f, 0.1f};
        l.sun_color = {1.0f, 1.0f, 1.0f};
        l.sun_intensity = 1.0f;
        l.ambient_color = {0.3f, 0.3f, 0.3f};
        l.shadow_strength = 0.85f;
        l.shadow_strength_scale = 1.0f;
        l.shadows_enabled = true;
        l.local_light_count = 1u;
        l.local_lights[0] = UnifiedLocalLight{
            .screen_pos = {0.35f, 0.5f, 0.0f},
            .screen_radius = 0.35f,
            .linear_color = {1.0f, 0.8f, 0.5f},
            .intensity = 0.05f,
            .active = true,
        };
        const auto low_opp = SolveCharacterShadow({160.0f, 120.0f}, 12.0f, 28.0f, l);
        l.local_lights[0].intensity = 0.38f;
        const auto mid_opp = SolveCharacterShadow({160.0f, 120.0f}, 12.0f, 28.0f, l);
        l.local_lights[0].intensity = 1.80f;
        const auto high_opp = SolveCharacterShadow({160.0f, 120.0f}, 12.0f, 28.0f, l);
        CHECK_FALSE(low_opp.has_secondary);
        CHECK(mid_opp.has_secondary);
        CHECK(high_opp.has_secondary);
        CHECK(mid_opp.secondary_opacity > 0.0f);
        CHECK(mid_opp.secondary_opacity < high_opp.secondary_opacity);
    }

    // 3. ShadowTemporalSmoother: edge-entry ramp, smooth convergence, and camera-cut snap.
    {
        ShadowTemporalSmoother smoother;
        CharacterShadowProjection target{};
        target.cast_dir_2d = {1.0f, 0.0f};
        target.cast_length_px = 24.0f;
        target.cast_opacity = 0.40f;
        target.contact_opacity = 0.35f;

        // First appearance near viewport edge ramps smoothly from 0 (no walking pop-in).
        const auto edge_first = smoother.Smooth(42u, {6.0f, 120.0f}, target, 0.016f, kDefaultShadowSmoothTauSec,
                                                kDefaultShadowCutDistancePx, {320u, 240u});
        CHECK(edge_first.cast_opacity < target.cast_opacity * 0.4f);
        CHECK(edge_first.contact_opacity < target.contact_opacity * 0.4f);

        // Direction change glides smoothly via shortest-arc blend without snapping.
        CharacterShadowProjection flipped = target;
        flipped.cast_dir_2d = {0.0f, 1.0f};
        const auto step1 = smoother.Smooth(42u, {10.0f, 120.0f}, flipped, 0.016f);
        CHECK(step1.cast_dir_2d.x > 0.5f);
        CHECK(step1.cast_dir_2d.y > 0.05f);
        CHECK(std::sqrt(step1.cast_dir_2d.x * step1.cast_dir_2d.x + step1.cast_dir_2d.y * step1.cast_dir_2d.y) ==
              doctest::Approx(1.0f).epsilon(1e-3f));

        auto settled = step1;
        for (int i = 0; i < 4; ++i) settled = smoother.Smooth(42u, {10.0f, 120.0f}, flipped, 0.016f);
        CHECK(settled.cast_dir_2d.y > 0.9f);
        CHECK(settled.cast_opacity > flipped.cast_opacity * 0.9f);

        // Teleport / camera-cut (> 48px) snaps immediately to target.
        const auto snapped = smoother.Smooth(42u, {200.0f, 120.0f}, flipped, 0.016f);
        CHECK(snapped.cast_dir_2d.y == doctest::Approx(1.0f).epsilon(1e-4f));
        CHECK(snapped.cast_opacity == doctest::Approx(flipped.cast_opacity));
        CHECK(smoother.ActiveCount() == 1u);
    }

    // 4. support_y ground projection, altitude attenuation, and feathered outer-ring alpha == 0.
    {
        const ankerl::unordered_dense::map<u64, WorldTextureSlot> empty_tex;
        SceneEnvironment env{};
        env.hd_lighting = true;
        env.sun_direction = {0.5f, 0.8f, 0.3f};
        env.sun_color = {1.0f, 0.96f, 0.9f, 1.0f};
        const auto post = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
        VisualFxSystem fx{};
        WeatherParticlePool pool{};
        const auto lighting = BuildWorldLightingState(env, post, fx, pool, {320u, 240u}, 1.0f);

        auto run_sprite = [&](f32 y_world, f32 support_y) -> Scene {
            Scene s;
            RenderFrameOutput f{};
            f.camera = MakeCam(10.0f, 0.1f, 100.0f, {0.0f, 0.0f, 0.0f});
            SceneSprite sp{};
            sp.world_space = true;
            sp.position = {0.0f, y_world, 0.0f};
            sp.size = {2.0f, 3.0f};
            sp.pivot = {0.5f, 1.0f};
            sp.texture_id = 777u;
            sp.layer = 2u;
            f.world_sprites.push_back(sp);
            contract::DrawMeta meta{};
            meta.struct_size = static_cast<u32>(sizeof(contract::DrawMeta));
            meta.draw_id = 777u;
            meta.render_class = 3u;
            meta.flags = contract::kDrawMetaFlagGrounded;
            meta.support_y = support_y;
            f.draw_meta.push_back(meta);
            const auto basis = BuildWorldCameraBasis(f.camera, {320u, 240u});
            AppendWorldGeometryWithBasis(s, f, basis, true, empty_tex, &lighting);
            return s;
        };

        const Scene grounded = run_sprite(0.0f, 0.0f);
        const Scene elevated = run_sprite(2.0f, 0.0f);
        REQUIRE(!grounded.quad_vertices.empty());
        REQUIRE(!elevated.quad_vertices.empty());

        auto max_alpha_and_has_zero = [](const Scene& s) -> std::pair<f32, bool> {
            f32 peak = 0.0f;
            bool has_zero = false;
            for (const auto& v : s.quad_vertices) {
                peak = std::max(peak, v.color.w);
                if (v.color.w == 0.0f) has_zero = true;
            }
            return {peak, has_zero};
        };
        const auto [g_peak, g_zero] = max_alpha_and_has_zero(grounded);
        const auto [e_peak, e_zero] = max_alpha_and_has_zero(elevated);
        CHECK(g_zero);
        CHECK(e_zero);
        CHECK(g_peak > e_peak);
        CHECK(grounded.quad_vertices.front().position.z > 0.0f);
    }

    // 5. 64 unified local lights selection + deterministic warm micro-flicker gate.
    {
        SceneEnvironment env{};
        env.hd_lighting = true;
        auto post = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
        VisualFxSystem fx{};
        fx.SetViewportSize(320.0f, 240.0f);
        for (u32 i = 0u; i < kMaxLocalLightSlots; ++i) {
            const f32 lx = 24.0f + 4.2f * static_cast<f32>(i);
            const f32 ly = 60.0f + 120.0f * static_cast<f32>(i % 4u) / 3.0f;
            REQUIRE(fx.SubmitLocalLight({.position = {lx, ly, 0.0f},
                                         .radius = 64.0f,
                                         .linear_color = {1.0f, 0.7f, 0.35f},
                                         .intensity = 1.2f + 0.05f * static_cast<f32>(i),
                                         .source_id = 10u + i,
                                         .active = true}));
        }
        WeatherParticlePool pool{};
        pool.Seed(7u);
        for (u32 i = 0u; i < 14u; ++i) {
            (void)pool.Emit({.kind = ParticleKind::Ember,
                             .layer = ParticleLayer::Effect,
                             .count = 1u,
                             .origin_x = 0.2f + 0.04f * static_cast<f32>(i),
                             .origin_y = 0.5f,
                             .speed = 0.0f,
                             .life_sec = 2.0f,
                             .emissive = 0.9f,
                             .color_rgb = 0xFFAA44u});
        }
        pool.Step(0.25f, WeatherPreset::Clear);

        const auto lit_a = BuildWorldLightingState(env, post, fx, pool, {320u, 240u}, 0.5f);
        const auto lit_b = BuildWorldLightingState(env, post, fx, pool, {320u, 240u}, 1.25f);
        CHECK(lit_a.local_light_count == kMaxUnifiedLocalLights);
        CHECK(lit_a.local_light_count <= kMaxUnifiedLocalLights);
        CHECK(lit_a.local_lights[0].linear_color.x != doctest::Approx(lit_b.local_lights[0].linear_color.x));

        post.reduced_motion = true;
        const auto calm_a = BuildWorldLightingState(env, post, fx, pool, {320u, 240u}, 0.5f);
        const auto calm_b = BuildWorldLightingState(env, post, fx, pool, {320u, 240u}, 1.25f);
        CHECK(calm_a.local_lights[0].linear_color.x == doctest::Approx(calm_b.local_lights[0].linear_color.x));
    }

    // 5b. Outdoor sky-hemisphere lift softens projected shadows while keeping indoor grounding clear.
    {
        WorldLightingState outdoor{};
        outdoor.viewport = {320u, 240u};
        outdoor.sun_direction = {0.7f, 0.6f, 0.25f};
        outdoor.sun_color = {1.0f, 0.96f, 0.88f};
        outdoor.sun_intensity = 1.0f;
        outdoor.ambient_color = {0.42f, 0.45f, 0.50f};
        outdoor.weather.sky_zenith = {0.26f, 0.36f, 0.56f};
        outdoor.weather.ground_bounce = {0.20f, 0.18f, 0.15f};
        outdoor.gi_strength = 0.85f;
        outdoor.shadow_strength = 0.85f;
        outdoor.ao_strength = 0.60f;
        outdoor.contact_strength = 0.75f;
        outdoor.shadow_strength_scale = 1.0f;
        outdoor.shadows_enabled = true;
        outdoor.is_interior = false;

        WorldLightingState indoor = outdoor;
        indoor.is_interior = true;

        const auto outdoor_sh = SolveCharacterShadow({160.0f, 120.0f}, 12.0f, 28.0f, outdoor);
        const auto indoor_sh = SolveCharacterShadow({160.0f, 120.0f}, 12.0f, 28.0f, indoor);
        CHECK(outdoor_sh.cast_opacity < indoor_sh.cast_opacity);
        CHECK(outdoor_sh.cast_opacity > 0.08f);
        CHECK(outdoor_sh.shadow_tint.z > indoor_sh.shadow_tint.z);
        CHECK((indoor_sh.cast_opacity > 0.18f && indoor_sh.contact_opacity > 0.25f));
    }

    // 6. Procedural 8-shape anti-aliased particle atlas + per-cell UV emission.
    {
        std::vector<byte> rgba;
        u32 w = 0u;
        u32 h = 0u;
        BuildProceduralParticleAtlasRgba8(rgba, w, h);
        REQUIRE((w == kParticleAtlasWidth && h == kParticleAtlasHeight && rgba.size() == usize{w} * h * 4u));
        auto cell_alpha = [&](u32 cell, u32 lx, u32 ly) -> u8 {
            const u32 ox = (cell % kParticleAtlasCols) * kParticleAtlasCellSize + lx;
            const u32 oy = (cell / kParticleAtlasCols) * kParticleAtlasCellSize + ly;
            return static_cast<u8>(rgba[(static_cast<usize>(oy) * w + ox) * 4u + 3u]);
        };
        for (u32 cell = 0u; cell < kParticleAtlasCols * kParticleAtlasRows; ++cell) {
            CHECK(cell_alpha(cell, 0u, 0u) == 0u);
            CHECK(cell_alpha(cell, kParticleAtlasCellSize - 1u, kParticleAtlasCellSize - 1u) == 0u);
            u8 max_a = 0u;
            for (u32 y = 0u; y < kParticleAtlasCellSize; ++y) {
                for (u32 x = 0u; x < kParticleAtlasCellSize; ++x) {
                    max_a = std::max(max_a, cell_alpha(cell, x, y));
                }
            }
            CHECK(max_a > 128u);
        }
        // Orb (cell 0) is bright at center; Ring (cell 3) is hollow at center.
        CHECK(cell_alpha(0u, 32u, 32u) > 200u);
        CHECK(cell_alpha(3u, 32u, 32u) < 32u);

        Scene pscene;
        pscene.particle_atlas_tex = TextureHandle{99u, 1u};
        VisualFxSystem fx{};
        WeatherParticlePool pool{};
        (void)pool.Emit({.kind = ParticleKind::StarGlimmer,
                         .layer = ParticleLayer::Effect,
                         .count = 1u,
                         .origin_x = 0.5f,
                         .origin_y = 0.5f,
                         .speed = 0.0f,
                         .life_sec = 2.0f,
                         .emissive = 0.8f,
                         .color_rgb = 0xFFFFFFu});
        pool.Step(0.25f, WeatherPreset::Clear);
        pscene.AppendFxGeometry(fx, pool, {320u, 240u});
        REQUIRE(pscene.quad_vertices.size() >= kQuadVertexCount);
        const u32 star_cell = ResolveParticleAtlasCell(ParticleKind::StarGlimmer);
        CHECK(star_cell == 2u);
        CHECK(ResolveParticleAtlasCell(ParticleKind::WindWisp) == 8u);
        CHECK(pscene.quad_vertices[0].texel.x >= static_cast<f32>(star_cell * kParticleAtlasCellSize));
        CHECK(pscene.quad_vertices[1].texel.x <= static_cast<f32>((star_cell + 1u) * kParticleAtlasCellSize));
    }

    // 7. Widescreen wing staged-actor veil & smooth reveal across 16:9 / 21:9 / 32:9.
    {
        for (const f32 aspect : std::array<f32, 3>{16.0f / 9.0f, 21.0f / 9.0f, 32.0f / 9.0f}) {
            WidescreenWingRevealTracker tracker;
            // Deep in widescreen wing: veiled completely to 0 alpha.
            const auto deep = tracker.Evaluate(501u, 0.96f, aspect, true, 0.016f);
            CHECK_FALSE(deep.revealed);
            CHECK(deep.alpha == doctest::Approx(0.0f));
            CHECK(deep.rgb_scale < 0.5f);

            // Moving into 4:3 core triggers reveal and smooth ease-out to 1.0 over ~0.35s.
            const auto enter = tracker.Evaluate(501u, 0.10f, aspect, true, 0.05f);
            CHECK(enter.revealed);
            CHECK(enter.alpha > 0.0f);
            CHECK(enter.alpha < 1.0f);

            WingRevealResult settled = enter;
            for (u32 step = 0u; step < 25u; ++step) {
                settled = tracker.Evaluate(501u, 0.10f, aspect, true, 0.02f);
            }
            CHECK(settled.alpha == doctest::Approx(1.0f));
            CHECK(settled.rgb_scale == doctest::Approx(1.0f));

            // Once revealed, stays 1.0 even if panning back into the wing until scene cut.
            const auto stays = tracker.Evaluate(501u, 0.96f, aspect, true, 0.016f);
            CHECK(stays.revealed);
            CHECK(stays.alpha == doctest::Approx(1.0f));

            tracker.ResetForSceneCut();
            CHECK(tracker.ActiveCount() == 0u);
            const auto after_cut = tracker.Evaluate(501u, 0.96f, aspect, true, 0.016f);
            CHECK_FALSE(after_cut.revealed);
            CHECK(after_cut.alpha == doctest::Approx(0.0f));
        }

        // 4:3 viewport keeps staged actors un-veiled; non-staged actors softly fade only at extreme border.
        CHECK(ComputeWidescreenWingAlpha(0.95f, 4.0f / 3.0f, true, false, 0.016f) == doctest::Approx(1.0f));
        CHECK(ComputeWidescreenWingAlpha(0.50f, 16.0f / 9.0f, false, false, 0.016f) == doctest::Approx(1.0f));
        CHECK(ComputeWidescreenWingAlpha(0.98f, 16.0f / 9.0f, false, false, 0.016f) < 0.8f);
    }

    // 8. LightPriorityTier sovereignty, SceneContinuityController, and audio-haptic skew bound.
    {
        WorldLightingState ls{};
        ls.viewport = {320u, 240u};
        ls.shadows_enabled = true;
        ls.shadow_strength = 1.0f;
        ls.sun_intensity = 0.25f;
        ls.local_lights[0] = UnifiedLocalLight{.screen_pos = {0.25f, 0.50f, 0.0f},
                                               .screen_radius = 0.60f,
                                               .linear_color = {1.0f, 0.85f, 0.65f},
                                               .intensity = 1.2f,
                                               .priority = LightPriorityTier::PersistentWorld,
                                               .active = true};
        ls.local_lights[1] = UnifiedLocalLight{.screen_pos = {0.75f, 0.50f, 0.0f},
                                               .screen_radius = 0.80f,
                                               .linear_color = {0.4f, 0.8f, 1.0f},
                                               .intensity = 4.0f,
                                               .priority = LightPriorityTier::SecondaryAccent,
                                               .active = true};
        ls.local_light_count = 2u;
        const auto sh = SolveCharacterShadow({160.0f, 120.0f}, 12.0f, 28.0f, ls);
        CHECK((sh.cast_dir_2d.x > 0.0f && sh.cast_opacity > 0.0f));

        SceneContinuityController cont;
        cont.BeginPhase(PresentationPhase::Field, ContinuitySnapshot{.exposure_ev = 0.0f, .ambient_scale = 1.0f});
        cont.BeginPhase(PresentationPhase::Battle, ContinuitySnapshot{.exposure_ev = 0.4f, .ambient_scale = 0.8f},
                        0.20f);
        const auto mid = cont.Step(0.10f);
        CHECK((cont.IsBlending() && mid.exposure_ev > 0.0f && mid.exposure_ev < 0.4f));
        const auto done = cont.Step(0.20f);
        CHECK((!cont.IsBlending() && done.exposure_ev == doctest::Approx(0.4f)));
        cont.NotifySceneWarp(PresentationPhase::Overworld, ContinuitySnapshot{.exposure_ev = -0.2f});
        CHECK((!cont.IsBlending() && cont.Current().exposure_ev == doctest::Approx(-0.2f)));

        // Zero-loss continuity across Menu/Camp/Shop/Fishing/DualPageMenu/Substate transitions.
        const ContinuitySnapshot rich_field{
            .exposure_ev = 0.15f,
            .ambient_scale = 0.92f,
            .shadow_opacity = 0.85f,
            .weather_intensity = 0.60f,
            .aspect_ratio = 16.0f / 9.0f,
            .water_intensity = 0.75f,
            .grade_strength = 0.90f,
        };
        cont.NotifySceneWarp(PresentationPhase::Field, rich_field);
        for (const PresentationPhase sub :
             std::array{PresentationPhase::Menu, PresentationPhase::Camp, PresentationPhase::Shop,
                        PresentationPhase::Fishing, PresentationPhase::DualPageMenu, PresentationPhase::Substate}) {
            cont.BeginSubstatePreserve(sub);
            const auto cur = cont.Step(0.05f);
            CHECK((cont.ActivePhase() == sub && cur.shadow_opacity == doctest::Approx(rich_field.shadow_opacity) &&
                   cur.ambient_scale == doctest::Approx(rich_field.ambient_scale) &&
                   cur.water_intensity == doctest::Approx(rich_field.water_intensity) &&
                   cur.weather_intensity == doctest::Approx(rich_field.weather_intensity) &&
                   cur.grade_strength == doctest::Approx(rich_field.grade_strength)));
        }

        CHECK((IsAudioHapticAligned(1000.0, 1015.0) && !IsAudioHapticAligned(1000.0, 1030.0)));
    }

    SUBCASE("split GameUI additive spell flashes honor modern and flash_reduction attenuation") {
        sim::RenderFrameOutput frame{};
        // Two-band untextured additive UI flash (e.g. y 0..1/3 and 1/3..1) plus small spark quad.
        frame.quads.push_back(sim::RenderQuad2D{.x = 0.0f,
                                                .y = 0.0f,
                                                .w = 1.0f,
                                                .h = 0.34f,
                                                .rgba = {1.0f, 1.0f, 1.0f, 1.0f},
                                                .layer = 10u,
                                                .blend = sim::BlendMode::Additive});
        frame.quads.push_back(sim::RenderQuad2D{.x = 0.0f,
                                                .y = 0.34f,
                                                .w = 1.0f,
                                                .h = 0.66f,
                                                .rgba = {1.0f, 1.0f, 1.0f, 1.0f},
                                                .layer = 10u,
                                                .blend = sim::BlendMode::Additive});
        frame.quads.push_back(sim::RenderQuad2D{.x = 0.45f,
                                                .y = 0.45f,
                                                .w = 0.05f,
                                                .h = 0.05f,
                                                .rgba = {1.0f, 1.0f, 1.0f, 1.0f},
                                                .layer = 10u,
                                                .blend = sim::BlendMode::Additive});

        Scene vanilla_scene{};
        REQUIRE(vanilla_scene.Geometry(frame, {}));
        REQUIRE(vanilla_scene.quad_vertices.size() == 12u);
        CHECK(vanilla_scene.quad_vertices[0].color.x == doctest::Approx(1.0f));
        CHECK(vanilla_scene.quad_vertices[4].color.x == doctest::Approx(1.0f));

        Scene modern_scene{};
        modern_scene.attenuate_ui_flashes = true;
        REQUIRE(modern_scene.Geometry(frame, {}));
        CHECK(modern_scene.quad_vertices[0].color.x == doctest::Approx(0.65f));
        CHECK(modern_scene.quad_vertices[4].color.x == doctest::Approx(0.65f));
        // Small additive spark quad is untouched.
        CHECK(modern_scene.quad_vertices[8].color.x == doctest::Approx(1.0f));

        Scene reduced_scene{};
        reduced_scene.attenuate_ui_flashes = true;
        reduced_scene.flash_reduction = true;
        REQUIRE(reduced_scene.Geometry(frame, {}));
        CHECK(reduced_scene.quad_vertices[0].color.x == doctest::Approx(0.18f));
        CHECK(reduced_scene.quad_vertices[4].color.x == doctest::Approx(0.18f));
        CHECK(reduced_scene.quad_vertices[8].color.x == doctest::Approx(1.0f));
    }
}

std::vector<byte> NormalTexelKtx2(u32 format, std::initializer_list<byte> texel, fixtures::Ktx2Metadata metadata = {}) {
    auto image = fixtures::Ktx2Header(format, {}, 0u, metadata);
    fixtures::PutLe32(image, 80u, static_cast<u32>(image.size()));
    fixtures::PutLe32(image, 88u, static_cast<u32>(texel.size()));
    fixtures::PutLe32(image, 96u, static_cast<u32>(texel.size()));
    image.insert(image.end(), texel);
    return image;
}

void CheckNormalOrientation(RenderFrameOutput& wall, u64 slope, const auto& sample) {
    // A positive U slope must face the lamp when mirrored, even on a rotated wall.
    auto& vertices = wall.world_meshes.front().vertices;
    for (auto& v : vertices) v.uv = {v.position.x > 0 ? 1.0f : 0.0f, v.position.y > 0 ? 0.0f : 1.0f};
    const auto away = sample(slope, "away.png");
    for (auto& v : vertices) v.uv.x = 1.0f - v.uv.x;
    const auto facing = sample(slope, "facing.png");
    CHECK(facing > away + 3);
    for (auto& v : vertices) {
        v.position = {0, v.position.y, -v.position.x};
        v.normal = {1, 0, 0};
    }
    wall.camera.angles.z = core::math::kHalfPi;
    wall.local_lights = {{1.5f, 0, 1, 5, 1, 1, 1, 1, 1, ENGINE_LIGHT_FLAG_WORLD_SPACE}};
    const auto rotated = sample(slope, "rotated.png");
    CHECK(std::abs(rotated - facing) <= 3);
    // Exchanging UV axes and the encoded slope channels preserves the world normal.
    for (auto& v : vertices) std::swap(v.uv.x, v.uv.y);
    wall.textures.push_back(
        {.id = 3u, .width = 1u, .height = 1u, .rgba8 = {byte{128}, byte{204}, byte{230}, byte{255}}, .revision = 1u});
    const auto transposed = sample(3u, "transposed.png");
    CHECK(std::abs(transposed - rotated) <= 3);
    for (auto& v : vertices) {
        v.position = {-v.position.z, 0, -v.position.y};
        v.normal = {0, 1, 0};
    }
    wall.camera.angles = {-core::math::kHalfPi, 0, 0};
    wall.local_lights = {{-1, 1.5f, 0, 5, 1, 1, 1, 1, 1, ENGINE_LIGHT_FLAG_WORLD_SPACE}};
    const auto floor = sample(3u, "floor.png");
    CHECK(std::abs(floor - transposed) <= 3);
    for (auto& v : vertices) v.uv += Vec2{0.25f, 0.5f};
    CHECK(sample(3u, "atlas_shift.png") == floor);

    HostBridge bridge{};
    constexpr u64 kMesh = 43u;
    bridge.retained_meshes.emplace(kMesh, std::move(wall.world_meshes.front()));
    wall.world_meshes.clear();
    wall.retained_mesh_draws.push_back({.mesh_handle = kMesh});
    wall.draw_meta.front().draw_id = kRetainedMeshDrawIdTag | kMesh;
    CHECK(std::abs(sample(3u, "retained_floor.png", &bridge) - floor) <= 3);
}

void CheckNormalChannels(Renderer& r, const fixtures::TemporaryDirectory& tmp) {
    auto post = MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp);
    post.cas.enabled = false;
    post.modern_lighting = true;
    post.pbr_shading = EffectIntensity::Strong;
    r.SetPostConfig(post);
    auto wall = MakeMatteWallFrame();
    wall.local_lights = {{-1, 0, 1.5f, 5, 1, 1, 1, 1, 1, ENGINE_LIGHT_FLAG_WORLD_SPACE}};
    auto& meta = wall.draw_meta.emplace_back();
    meta.struct_size = sizeof(meta);
    meta.draw_id = kDynamicMeshDrawIdTag;
    // Same RG as the two-component map, but the explicit blue channel must survive.
    wall.textures.push_back(
        {.id = 2u, .width = 1u, .height = 1u, .rgba8 = {byte{204}, byte{128}, byte{0}, byte{255}}, .revision = 1u});
    const auto sample = [&](u64 id, StrView name, const HostBridge* bridge = nullptr) {
        meta.normal_tex_id = id;
        return PixelRgbSum(CaptureFrame(r, tmp, name, wall, bridge), 80, 60);
    };
    modding::SpriteExtensionTile tile{};
    tile.pack_id = Fnv1a64Str("base");
    const auto xy = sample(tile.TextureId("slope.ktx2"), "rg.png");
    const auto swapped = sample(tile.TextureId("packed.ktx2"), "swapped.png");
    tile.pack_id = Fnv1a64Str("override");
    const auto slope = tile.TextureId("slope.ktx2");
    const auto xyz = sample(slope, "rgb.png");
    const auto swizzled_zero = sample(tile.TextureId("packed.ktx2"), "swizzled_zero.png");
    const auto explicit_zero = sample(2u, "rgba.png");
    const auto flat = sample(0u, "flat.png");
    INFO("RG ", xy, ", RGB ", xyz, ", RGBA zero blue ", explicit_zero, ", flat ", flat);
    CHECK(std::abs(xy - xyz) <= 3);
    CHECK(swapped == xy);
    CHECK(swizzled_zero == explicit_zero);
    CHECK(std::abs(xy - explicit_zero) > 3);
    CHECK(std::abs(xy - flat) > 3);

    CheckNormalOrientation(wall, slope, sample);
}

void CheckSpriteMaterialOverride(Renderer& r, const fixtures::TemporaryDirectory& tmp, RenderFrameOutput& frame) {
    // Both packs name the same files. The winning tile must sample its own emissive map.
    constexpr StrView kExtJson = R"json({
        "schema": 2,
        "areas": [7],
        "tiles": [{
            "id": "cape_overlay",
            "op": "replace",
            "layer": "front",
            "parent_joint": {"u": 0, "v": 0, "size": 16},
            "rel_x": 0,
            "rel_y": 0,
            "w": 16,
            "h": 16,
            "file_1x": "cape.png",
            "file_4x": "cape.png",
            "material": {"emissive_map": "light.png", "normal_map": "slope.ktx2", "orm_map": "packed.ktx2"}
        }]
    })json";
    const auto black = EncodePNG(1u, 1u, std::array{byte{0}, byte{0}, byte{0}, byte{255}});
    const auto red = EncodePNG(1u, 1u, std::array{byte{255}, byte{0}, byte{0}, byte{255}});
    const auto blue = EncodePNG(1u, 1u, std::array{byte{0}, byte{0}, byte{255}, byte{255}});
    REQUIRE((black && red && blue));
    auto ext_mount = io::MakeMemoryMount({
        {"media/sprite_extensions/base/extensions.json", fixtures::ToBytes(kExtJson)},
        {"media/sprite_extensions/base/cape.png", *black},
        {"media/sprite_extensions/base/light.png", *red},
        {"media/sprite_extensions/base/slope.ktx2", NormalTexelKtx2(16u, {byte{204}, byte{128}})},
        {"media/sprite_extensions/base/packed.ktx2",
         NormalTexelKtx2(16u, {byte{128}, byte{204}}, {{"KTXswizzle", "grba"}})},
        {"media/sprite_extensions/override/extensions.json", fixtures::ToBytes(kExtJson)},
        {"media/sprite_extensions/override/cape.png", *black},
        {"media/sprite_extensions/override/light.png", *blue},
        {"media/sprite_extensions/override/slope.ktx2", NormalTexelKtx2(23u, {byte{204}, byte{128}, byte{230}})},
        {"media/sprite_extensions/override/packed.ktx2",
         NormalTexelKtx2(16u, {byte{204}, byte{128}}, {{"KTXswizzle", "rg01"}})},
    });
    REQUIRE(ext_mount.has_value());
    io::Vfs ext_vfs;
    ext_vfs.Add(*ext_mount);
    const auto loaded_packs = r.ReloadSpriteExtensions(ext_vfs);
    REQUIRE((loaded_packs.has_value() && *loaded_packs == 2u && r.SpriteExtensions().PackCount() == 2u));
    r.SetActiveAreaId(7u);
    frame.quads.clear();
    frame.draw_meta.clear();
    const auto composed = CaptureFrame(r, tmp, "sprite_override.png", frame);
    const usize center = (60u * kCaptureWidth + 80u) * 4u;
    CHECK(static_cast<int>(composed.rgba8[center + 2u]) > static_cast<int>(composed.rgba8[center]) + 100);
    CheckNormalChannels(r, tmp);
}

TEST_CASE("renderer: live compare_split, occlusion_reveal 0..7, continuity, alive_world_cue, and sprite_extensions") {
    // 1. Unbounded display extent when max_texture_dim=0 vs proportional clamp to driver max_texture_dim.
    DisplayInput huge_in{};
    huge_in.drawable_width = huge_in.logical_width = 1280;
    huge_in.drawable_height = huge_in.logical_height = 720;
    DisplayConfig huge_cfg{};
    huge_cfg.internal_res = InternalResolution{0u, 12000u, 6000u};
    const ViewportPlan unclamped_plan = ResolveViewportPlan(huge_in, huge_cfg, true, 0u);
    const ViewportPlan clamped_plan = ResolveViewportPlan(huge_in, huge_cfg, true, 8192u);
    CHECK((unclamped_plan.render_extent == UVec2{12000u, 6000u} && clamped_plan.render_extent == UVec2{8192u, 4096u}));

    // 2. Live Renderer paths: SetCompareSplit, OcclusionReveal 0..7 + DrawMeta, ContinuityController, AliveWorldCue,
    // and SpriteExtensionRegistry::ResolveComposition.
    Renderer r;
    if (!r.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;
    if (r.Caps().is_software_rasterizer || !rhi::HasHdrTargetSupport(r.Caps()) || !r.Caps().supports_depth_mrt) return;

    CHECK(r.CompareSplit() == doctest::Approx(0.0f));
    r.SetCompareSplit(0.50f);
    CHECK(r.CompareSplit() == doctest::Approx(0.50f));
    r.SetCompareSplit(std::numeric_limits<f32>::quiet_NaN());
    CHECK(r.CompareSplit() == doctest::Approx(0.0f));

    const fixtures::TemporaryDirectory tmp;
    const auto render_img = [&](const RenderFrameOutput& f, StrView name) -> DecodedImage {
        return CaptureFrame(r, tmp, name, f);
    };

    RenderFrameOutput frame{};
    frame.camera = MakeCam(10.0f, 0.1f, 100.0f);
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    frame.environment.hd_lighting = true;
    frame.environment.ambient_color = {0.70f, 0.72f, 0.76f, 1.0f};
    frame.environment.sun_color = {1.0f, 0.96f, 0.90f, 1.0f};

    SceneTexture white_tex{};
    white_tex.id = 1u;
    white_tex.width = 16u;
    white_tex.height = 16u;
    white_tex.revision = 1u;
    white_tex.rgba8.assign(16u * 16u * 4u, byte{255u});
    frame.textures.push_back(white_tex);

    // Foreground occluder wall tagged with ENGINE_DRAW_META_FLAG_OCCLUDER covering [48..84] x [24..96],
    // drawn in front of the actor so pixel (80, 60) is occluded wall adjacent to exposed actor pixels.
    frame.quads.push_back({.x = 0.30f,
                           .y = 0.20f,
                           .w = 0.225f,
                           .h = 0.60f,
                           .rgba = {0.35f, 0.38f, 0.42f, 1.0f},
                           .depth = 0.25f,
                           .layer = 3u,
                           .blend = BlendMode::Alpha});
    contract::DrawMeta wall_meta{};
    wall_meta.struct_size = static_cast<u32>(sizeof(contract::DrawMeta));
    wall_meta.draw_id = 0u;
    wall_meta.render_class = 2u;
    wall_meta.flags = contract::kDrawMetaFlagOccluder;
    frame.draw_meta.push_back(wall_meta);

    // Actor positioned behind the occluder wall (partially peeking out to the right).
    SceneSprite actor{};
    actor.world_space = false;
    actor.position = {0.44f, 0.35f, 0.55f};
    actor.size = {0.16f, 0.30f};
    actor.pivot = {0.0f, 0.0f};
    actor.color = {0.95f, 0.85f, 0.65f, 1.0f};
    actor.texture_id = 1u;
    actor.layer = 2u;
    frame.world_sprites.push_back(actor);

    // Verify all 8 OcclusionReveal modes (0..7) execute cleanly through FrameGraph and mode 1 differs from mode 0.
    Hd2dPostConfig occ_cfg = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    occ_cfg.vignette.enabled = false;
    occ_cfg.bloom.enabled = false;
    occ_cfg.occlusion_reveal = 0u;
    occ_cfg.occlusion_reveal_strength = 0.85f;
    occ_cfg.occlusion_reveal_softness = 0.60f;
    r.SetPostConfig(occ_cfg);
    const DecodedImage img_occ_off = render_img(frame, "occ_mode_0.png");
    const usize field_passes = r.LastPostPassCount();
    CHECK(field_passes > 0u);

    // Fishing presentation phase bypasses redundant full-res RC + AO/shadow/reflection passes on water.
    {
        RenderFrameOutput fishing_frame{};
        fishing_frame.camera = MakeCam(10.0f, 0.1f, 100.0f);
        fishing_frame.clear_color = {0.06f, 0.14f, 0.24f, 1.0f};
        fishing_frame.environment.hd_lighting = true;
        fishing_frame.environment.presentation_phase = static_cast<u8>(PresentationPhase::Fishing);
        fishing_frame.quads.push_back({.x = 0.0f,
                                       .y = 0.0f,
                                       .w = 1.0f,
                                       .h = 1.0f,
                                       .rgba = {0.10f, 0.42f, 0.64f, 1.0f},
                                       .depth = 0.5f,
                                       .layer = 1u});
        const DecodedImage fishing_img = render_img(fishing_frame, "fishing_fast_path.png");
        const usize fishing_passes = r.LastPostPassCount();
        CHECK(PixelRgbSum(fishing_img, 80u, 60u) > 0);
        CHECK(fishing_passes > 0u);
        if (r.Caps().supports_compute) {
            CHECK(fishing_passes + 2u <= field_passes);
        } else {
            CHECK(fishing_passes < field_passes);
        }
    }

    for (u8 mode = 1u; mode <= 7u; ++mode) {
        occ_cfg.occlusion_reveal = mode;
        r.SetPostConfig(occ_cfg);
        const DecodedImage img_mode = render_img(frame, Str{"occ_mode_"} + std::to_string(mode) + ".png");
        if (mode == 1u) {
            CHECK(PixelRgbSum(img_mode, 80u, 60u) != PixelRgbSum(img_occ_off, 80u, 60u));
        }
    }

    // Verify SetCompareSplit(0.5f) splits left (raw) vs right (graded) visually.
    occ_cfg.occlusion_reveal = 0u;
    occ_cfg.color_grade = 8u; // Sepia on right half
    occ_cfg.tonemap.exposure_ev = 0.75f;
    r.SetPostConfig(occ_cfg);
    r.SetCompareSplit(0.0f);
    const DecodedImage img_no_split = render_img(frame, "split_off.png");
    r.SetCompareSplit(0.5f);
    const DecodedImage img_split = render_img(frame, "split_half.png");
    const usize left_px = (static_cast<usize>(60u) * kCaptureWidth + 52u) * 4u;
    const bool left_differs = img_split.rgba8[left_px] != img_no_split.rgba8[left_px] ||
                              img_split.rgba8[left_px + 1u] != img_no_split.rgba8[left_px + 1u] ||
                              img_split.rgba8[left_px + 2u] != img_no_split.rgba8[left_px + 2u];
    CHECK(left_differs);
    r.SetCompareSplit(0.0f);

    // Verify live SceneContinuityController ticking inside StepVisualFx modulates rendered exposure smoothly.
    occ_cfg.color_grade = 0u;
    occ_cfg.tonemap.exposure_ev = 0.0f;
    r.SetPostConfig(occ_cfg);
    r.NotifySceneWarp(PresentationPhase::Field, ContinuitySnapshot{.exposure_ev = -1.2f, .ambient_scale = 0.5f});
    const DecodedImage img_dark = render_img(frame, "cont_dark.png");
    r.BeginPresentationPhase(PresentationPhase::Battle, ContinuitySnapshot{.exposure_ev = 0.8f, .ambient_scale = 1.2f},
                             0.20f);
    r.StepVisualFx(0.10f);
    CHECK(r.Continuity().IsBlending());
    const DecodedImage img_mid = render_img(frame, "cont_mid.png");
    r.StepVisualFx(0.20f);
    CHECK_FALSE(r.Continuity().IsBlending());
    const DecodedImage img_bright = render_img(frame, "cont_bright.png");
    CHECK(PixelRgbSum(img_bright, 80u, 60u) > PixelRgbSum(img_dark, 80u, 60u));
    CHECK(PixelRgbSum(img_mid, 80u, 60u) >= PixelRgbSum(img_dark, 80u, 60u));

    // Verify live AliveWorldCue, SubmitLocalLight, and SubmitShadowCaster dispatch through Renderer.
    const VisualDispatchResult cue_res = r.DispatchAliveWorldCue(AliveWorldCue::BattleCrit, {80.0f, 60.0f}, 0.5f);
    CHECK((cue_res.emitted_particles > 0u || cue_res.impulse_id > 0u || cue_res.wave_triggered));
    CHECK(r.SubmitLocalLight(LocalLightSlot{.position = {80.0f, 60.0f, 0.0f},
                                            .radius = 48.0f,
                                            .linear_color = {1.0f, 0.8f, 0.4f},
                                            .intensity = 1.0f,
                                            .source_id = 42u,
                                            .active = true}));
    CHECK(r.SubmitShadowCaster(ShadowCasterDesc{.foot_pos = {80.0f, 70.0f, 0.0f},
                                                .radius = 12.0f,
                                                .height = 24.0f,
                                                .opacity = 0.9f,
                                                .entity_id = 99u,
                                                .active = true}));
    CHECK(r.Draw(frame, kCaptureWidth, kCaptureHeight));

    // Verify live SpriteExtensionRegistry::LoadFromVfs + ResolveComposition during sprite submission.
    constexpr StrView kExtJson = R"json({
        "schema": 2,
        "areas": [7],
        "tiles": [{
            "id": "cape_overlay",
            "op": "attach",
            "layer": "front",
            "parent_joint": {"u": 0, "v": 0, "size": 16},
            "rel_x": 2,
            "rel_y": 0,
            "w": 16,
            "h": 16,
            "file_1x": "cape_1x.png",
            "file_4x": "cape_4x.png"
        }]
    })json";
    auto ext_mount = io::MakeMemoryMount({
        {"media/sprite_extensions/test_pack/extensions.json", fixtures::ToBytes(kExtJson)},
    });
    REQUIRE(ext_mount.has_value());
    io::Vfs ext_vfs;
    ext_vfs.Add(*ext_mount);
    const auto loaded_packs = r.ReloadSpriteExtensions(ext_vfs);
    REQUIRE((loaded_packs.has_value() && *loaded_packs == 1u && r.SpriteExtensions().PackCount() == 1u));
    r.SetActiveAreaId(7u);
    CHECK(r.Draw(frame, kCaptureWidth, kCaptureHeight));

    CheckSpriteMaterialOverride(r, tmp, frame);

    // Unified-entity sprite overrides: parent + 2 wings inherit white shimmer RGB + flash + fade
    // and emit EXACTLY ONE unified shadow spanning the whole entity (zero duplicate wing shadows).
    {
        constexpr StrView kUnifiedWingsJson = R"json({
            "schema": 1,
            "areas": [7],
            "tiles": [
                {
                    "id": "wing_left",
                    "op": "attach",
                    "layer": "behind",
                    "parent_joint": {"u": 0, "v": 0, "size": 16},
                    "rel_x": -16,
                    "rel_y": 0,
                    "w": 16,
                    "h": 16,
                    "file_1x": "wing_l.png",
                    "file_4x": "wing_l_4x.png"
                },
                {
                    "id": "wing_right",
                    "op": "attach",
                    "layer": "front",
                    "parent_joint": {"u": 0, "v": 0, "size": 16},
                    "rel_x": 16,
                    "rel_y": 0,
                    "w": 16,
                    "h": 16,
                    "file_1x": "wing_r.png",
                    "file_4x": "wing_r_4x.png"
                }
            ]
        })json";
        auto wing_mount = io::MakeMemoryMount({
            {"media/sprite_extensions/wings_pack/extensions.json", fixtures::ToBytes(kUnifiedWingsJson)},
        });
        REQUIRE(wing_mount.has_value());
        io::Vfs wing_vfs;
        wing_vfs.Add(*wing_mount);
        modding::SpriteExtensionRegistry wing_reg{};
        REQUIRE(wing_reg.LoadFromVfs(wing_vfs).has_value());

        const ankerl::unordered_dense::map<u64, WorldTextureSlot> empty_tex;
        SceneEnvironment env{};
        env.hd_lighting = true;
        env.sun_direction = {0.5f, 0.8f, 0.3f};
        env.sun_color = {1.0f, 0.96f, 0.90f, 1.0f};
        const auto post = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
        VisualFxSystem fx{};
        WeatherParticlePool pool{};
        const auto lighting = BuildWorldLightingState(env, post, fx, pool, {320u, 240u}, 1.0f);

        RenderFrameOutput uf{};
        uf.camera = MakeCam(10.0f, 0.1f, 100.0f, {0.0f, 0.0f, 0.0f});
        SceneSprite boss{};
        boss.world_space = true;
        boss.position = {0.0f, 0.0f, 0.0f};
        boss.size = {2.0f, 2.5f};
        boss.pivot = {0.5f, 1.0f};
        boss.color = {1.72f, 1.72f, 1.72f, 0.85f};
        boss.texture_id = 888u;
        boss.layer = 2u;
        boss.flash = true;
        boss.joint_u = 0u;
        boss.joint_v = 0u;
        boss.joint_size = 16u;
        boss.area_id = 7u;
        uf.world_sprites.push_back(boss);
        contract::DrawMeta meta{};
        meta.struct_size = static_cast<u32>(sizeof(contract::DrawMeta));
        meta.draw_id = 888u;
        meta.render_class = 3u;
        meta.flags = contract::kDrawMetaFlagGrounded;
        meta.support_y = 0.0f;
        uf.draw_meta.push_back(meta);

        const auto basis = BuildWorldCameraBasis(uf.camera, {320u, 240u});
        const SpriteCompositionContext comp_ctx{.registry = &wing_reg, .area_id = 7u, .anim_time_sec = 1.0};

        Scene unified_scene;
        AppendWorldGeometryWithBasis(unified_scene, uf, basis, true, empty_tex, &lighting, &comp_ctx);
        REQUIRE(unified_scene.projected_sprites.size() == 3u);
        for (const auto& psp : unified_scene.projected_sprites) {
            CHECK(psp.flash);
            CHECK(psp.color.x == doctest::Approx(1.72f));
            CHECK(psp.color.y == doctest::Approx(1.72f));
            CHECK(psp.color.z == doctest::Approx(1.72f));
            CHECK(psp.color.w == doctest::Approx(0.85f));
        }

        // Compare unified shadow quad vertex count against single-sprite baseline: must be identical (1 shadow, not 3).
        Scene single_scene;
        AppendWorldGeometryWithBasis(single_scene, uf, basis, true, empty_tex, &lighting, nullptr);
        REQUIRE(!single_scene.quad_vertices.empty());
        CHECK(unified_scene.quad_vertices.size() == single_scene.quad_vertices.size());
    }
}

TEST_CASE("lighting: focused beam particles and high-chroma accent lights tighten diffuse spread") {
    // 1. ParticleKind::LightBeam casts a tighter, less diffuse local light than an isotropic emitter at equal emissive.
    WeatherParticlePool beam_pool{};
    WeatherParticlePool orb_pool{};
    beam_pool.Seed(42u);
    orb_pool.Seed(42u);
    REQUIRE(beam_pool.Emit({.kind = ParticleKind::LightBeam,
                            .layer = ParticleLayer::EffectFront,
                            .count = 1u,
                            .origin_x = 0.5f,
                            .origin_y = 0.5f,
                            .speed = 0.0f,
                            .size = 1.0f,
                            .life_sec = 2.0f,
                            .emissive = 1.0f,
                            .color_rgb = 0xFF2030u,
                            .alpha_scale = 1.0f}) == 1u);
    REQUIRE(orb_pool.Emit({.kind = ParticleKind::FlameCinder,
                           .layer = ParticleLayer::EffectFront,
                           .count = 1u,
                           .origin_x = 0.5f,
                           .origin_y = 0.5f,
                           .speed = 0.0f,
                           .size = 1.0f,
                           .life_sec = 2.0f,
                           .emissive = 1.0f,
                           .color_rgb = 0xFF2030u,
                           .alpha_scale = 1.0f}) == 1u);
    beam_pool.Step(0.5f, WeatherPreset::Clear);
    orb_pool.Step(0.5f, WeatherPreset::Clear);
    std::array<ParticleLight, kMaxWeatherParticleLights> beam_lights{};
    std::array<ParticleLight, kMaxWeatherParticleLights> orb_lights{};
    REQUIRE(beam_pool.FillParticleLights(beam_lights, 320.0f) == 1u);
    REQUIRE(orb_pool.FillParticleLights(orb_lights, 320.0f) == 1u);
    CHECK(beam_lights[0].radius < orb_lights[0].radius);
    CHECK(beam_lights[0].intensity < orb_lights[0].intensity);

    // 2. High-chroma SecondaryAccent lights tighten screen_radius while PersistentWorld lights preserve full reach.
    SceneEnvironment env{};
    env.hd_lighting = true;
    env.interior = true;
    auto post = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    post.reduced_motion = true;
    WeatherParticlePool empty_pool{};

    VisualFxSystem fx_neutral{};
    VisualFxSystem fx_laser{};
    VisualFxSystem fx_world{};
    REQUIRE(fx_neutral.SubmitLocalLight({.position = {160.0f, 120.0f, 0.0f},
                                         .radius = 60.0f,
                                         .linear_color = {1.0f, 0.92f, 0.84f},
                                         .intensity = 1.0f,
                                         .source_id = 1u,
                                         .priority = LightPriorityTier::SecondaryAccent,
                                         .active = true}));
    REQUIRE(fx_laser.SubmitLocalLight({.position = {160.0f, 120.0f, 0.0f},
                                       .radius = 60.0f,
                                       .linear_color = {1.0f, 0.04f, 0.08f},
                                       .intensity = 1.0f,
                                       .source_id = 2u,
                                       .priority = LightPriorityTier::SecondaryAccent,
                                       .active = true}));
    REQUIRE(fx_world.SubmitLocalLight({.position = {160.0f, 120.0f, 0.0f},
                                       .radius = 60.0f,
                                       .linear_color = {1.0f, 0.04f, 0.08f},
                                       .intensity = 1.0f,
                                       .source_id = 3u,
                                       .priority = LightPriorityTier::PersistentWorld,
                                       .active = true}));

    const auto lit_neutral = BuildWorldLightingState(env, post, fx_neutral, empty_pool, {320u, 240u}, 0.0f);
    const auto lit_laser = BuildWorldLightingState(env, post, fx_laser, empty_pool, {320u, 240u}, 0.0f);
    const auto lit_world = BuildWorldLightingState(env, post, fx_world, empty_pool, {320u, 240u}, 0.0f);
    REQUIRE((lit_neutral.local_light_count == 1u && lit_laser.local_light_count == 1u &&
             lit_world.local_light_count == 1u));
    CHECK(lit_laser.local_lights[0].screen_radius < lit_neutral.local_lights[0].screen_radius);
    CHECK(lit_world.local_lights[0].screen_radius == doctest::Approx(lit_neutral.local_lights[0].screen_radius));
}

TEST_CASE("lighting: particle lights follow the visible quad across a wide viewport") {
    WeatherParticlePool pool{};
    REQUIRE(pool.Emit({.kind = ParticleKind::RainSplash,
                       .count = 1u,
                       .origin_x = 0.75f,
                       .origin_y = 0.25f,
                       .spread_x = 0.0f,
                       .spread_y = 0.0f,
                       .emissive = 1.0f,
                       .world_anchored = true}) == 1u);
    pool.ApplyCameraParallax(0.125f, -0.125f);
    constexpr UVec2 kViewport{1280u, 720u};
    std::array<WeatherParticleVertex, kVerticesPerWeatherParticle> quad{};
    REQUIRE(pool.FillParticleVertices(quad, kViewport.x, kViewport.y) == quad.size());
    const Vec2 center{0.5f * (quad[0].x + quad[2].x), 0.5f * (quad[0].y + quad[2].y)};
    CHECK((center.x == 800.0f && center.y == 270.0f));
    SceneEnvironment env{};
    env.hd_lighting = true;
    const auto post = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    VisualFxSystem fx{};
    const auto lighting = BuildWorldLightingState(env, post, fx, pool, kViewport, 0.0f);
    REQUIRE(lighting.local_light_count == 1u);
    CHECK(lighting.local_lights[0].screen_pos.x * kViewport.x == doctest::Approx(center.x));
    CHECK(lighting.local_lights[0].screen_pos.y * kViewport.y == doctest::Approx(center.y));
    Scene scene{};
    scene.AppendFxGeometry(fx, pool, kViewport, &lighting, 0.0f);
    REQUIRE(scene.local_lights.count == 1u);
    CHECK(scene.local_lights.pos_radius[0].x == doctest::Approx(center.x));
    CHECK(scene.local_lights.pos_radius[0].y == doctest::Approx(center.y));
}

Vec2 ParticleCentroid(const DecodedImage& image) {
    Vec2 sum{};
    f32 weight = 0.0f;
    for (u32 y = 0u; y < image.height; ++y) {
        for (u32 x = 0u; x < image.width; ++x) {
            const f32 brightness = static_cast<f32>(PixelRgbSum(image, x, y));
            sum += Vec2{static_cast<f32>(x) + 0.5f, static_cast<f32>(y) + 0.5f} * brightness;
            weight += brightness;
        }
    }
    REQUIRE(weight > 0.0f);
    return sum / weight;
}

RenderFrameOutput MakeWorldSplash(Renderer& r, Vec2 origin, f32 emissive) {
    r.SetPostConfig(MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp));
    RenderFrameOutput frame{};
    frame.camera = MakeCam();
    frame.environment.hd_lighting = true;
    frame.clear_color = {0, 0, 0, 1};
    REQUIRE(r.WeatherParticles().Emit({.kind = ParticleKind::RainSplash,
                                       .count = 1u,
                                       .origin_x = origin.x,
                                       .origin_y = origin.y,
                                       .spread_x = 0.0f,
                                       .spread_y = 0.0f,
                                       .emissive = emissive,
                                       .world_anchored = true}) == 1u);
    return frame;
}

TEST_CASE("renderer: world particles pan on the first frame and new cues use the current camera") {
    Renderer r;
    if (!r.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;
    auto frame = MakeWorldSplash(r, {0.5f, 0.5f}, 0.0f);
    auto& pool = r.WeatherParticles();
    const fixtures::TemporaryDirectory tmp;
    const auto initial = CaptureFrame(r, tmp, "initial.png", frame);
    frame.camera.target = {1.0f, 0.5f, 0.0f};
    const auto panned = CaptureFrame(r, tmp, "panned.png", frame);
    const auto stopped = CaptureFrame(r, tmp, "stopped.png", frame);
    CHECK((initial.rgba8 != panned.rgba8));
    CHECK((panned.rgba8 == stopped.rgba8));
    const Vec2 shift = ParticleCentroid(initial) - ParticleCentroid(panned);
    const auto basis = BuildWorldCameraBasis(frame.camera, {kCaptureWidth, kCaptureHeight});
    const f32 dx = basis.half_focal_x / basis.distance;
    const f32 dy = -0.5f * basis.half_focal_y / basis.distance;
    CHECK(std::abs(shift.x - dx * kCaptureWidth) < 1.0f);
    CHECK(std::abs(shift.y - dy * kCaptureHeight) < 1.0f);

    // Explicit simulation scroll already accounts for this frame's camera motion.
    r.StepVisualFx(0.02f, {dx, 0.0f});
    frame.camera.target.x += 1.0f;
    REQUIRE(r.Draw(frame, kCaptureWidth, kCaptureHeight));
    std::array<WeatherParticleVertex, kVerticesPerWeatherParticle> quad{};
    REQUIRE(pool.FillParticleVertices(quad, 320.0f, 240.0f) == quad.size());
    CHECK(0.5f * (quad[0].x + quad[2].x) == doctest::Approx((0.5f - 2.0f * dx) * 320.0f));

    ++frame.camera.cut_epoch;
    frame.camera.target = {};
    REQUIRE(r.Draw(frame, kCaptureWidth, kCaptureHeight));
    REQUIRE(pool.ActiveCount() == 0u);
    frame.camera.target = {2.0f, 0.0f, 0.0f};
    auto& cue = frame.vfx_cues.emplace_back();
    cue.motif_id = static_cast<u32>(AliveWorldCue::FieldCampfire);
    cue.x = 0.75f;
    cue.y = 0.25f;
    cue.z = 6.0f;
    cue.flags = 1u << 3u; // normalized viewport coordinates
    REQUIRE(r.Draw(frame, kCaptureWidth, kCaptureHeight));
    r.StepVisualFx(0.02f);
    REQUIRE(pool.FillParticleVertices(quad, 320.0f, 240.0f) == quad.size());
    CHECK(std::abs(0.5f * (quad[0].x + quad[2].x) - 240.0f) < 20.0f);
    CHECK(std::abs(0.5f * (quad[0].y + quad[2].y) - 60.0f) < 15.0f);
    std::array<ParticleLight, kMaxWeatherParticleLights> lights{};
    const usize count = pool.FillParticleLights(lights, Vec2{320.0f, 240.0f});
    REQUIRE(count > 0u);
    for (usize i = 0; i < count; ++i) CHECK(lights[i].view_z == cue.z);
}

TEST_CASE("renderer: world particles follow a fixed point during orbit, dolly and focal zoom") {
    Renderer r;
    if (!r.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;
    auto frame = MakeWorldSplash(r, {0.62f, 0.42f}, 1.0f);
    auto& pool = r.WeatherParticles();
    const fixtures::TemporaryDirectory tmp;
    constexpr Vec3 kPoint{2.0f, 1.0f, 0.0f};
    const auto check_frame = [&](StrView name) {
        const auto image = CaptureFrame(r, tmp, name, frame);
        const Vec2 center = ParticleCentroid(image);
        const auto cam = BuildWorldCameraBasis(frame.camera, {kCaptureWidth, kCaptureHeight});
        const Vec3 delta = kPoint - cam.eye;
        const f32 z = core::math::Dot(delta, cam.forward);
        const f32 x = (0.5f + core::math::Dot(delta, cam.right) * cam.half_focal_x / z) * kCaptureWidth;
        const f32 y = (0.5f - core::math::Dot(delta, cam.up) * cam.half_focal_y / z) * kCaptureHeight;
        CAPTURE(name);
        CHECK(std::abs(center.x - x) < 1.0f);
        CHECK(std::abs(center.y - y) < 1.0f);
        std::array<ParticleLight, 1u> light{};
        REQUIRE(pool.FillParticleLights(light, Vec2{kCaptureWidth, kCaptureHeight}) == 1u);
        CHECK(light[0].x == doctest::Approx(x));
        CHECK(light[0].y == doctest::Approx(y));
        CHECK(light[0].view_z == doctest::Approx(z));
    };
    check_frame("start.png");
    frame.camera.angles = {-0.52f, 0.0f, 0.785398f};
    check_frame("orbit.png");
    frame.camera.distance = 7.0f;
    check_frame("dolly.png");
    frame.camera.focal_length = 2.0f;
    check_frame("zoom.png");
    frame.camera = MakeCam();
    check_frame("return.png");
}

TEST_CASE("lighting: world cues retain depth through clipping while screen cues stay fixed") {
    WeatherParticlePool pool{};
    ParticleEmitParams burst{.kind = ParticleKind::RainSplash,
                             .count = 1u,
                             .origin_x = 0.6f,
                             .spread_x = 0.0f,
                             .spread_y = 0.0f,
                             .emissive = 1.0f,
                             .world_anchored = true};
    REQUIRE(pool.EmitCue(burst, 4.0f) == 1u);
    burst.world_anchored = false;
    REQUIRE(pool.EmitCue(burst, 7.0f) == 1u);
    constexpr UVec2 kViewport{320u, 240u};
    const auto start = BuildWorldCameraBasis(MakeCam(10.0f), kViewport);
    const auto closer = BuildWorldCameraBasis(MakeCam(8.0f), kViewport);
    const auto past = BuildWorldCameraBasis(MakeCam(5.0f), kViewport);
    std::array<ParticleLight, 2u> lights{};
    pool.UpdateCamera(nullptr, &start, false);
    REQUIRE(pool.FillParticleLights(lights, Vec2{320.0f, 240.0f}) == 2u);
    const f32 radius = lights[0].radius;
    pool.UpdateCamera(&start, &closer, false);
    REQUIRE(pool.FillParticleLights(lights, Vec2{320.0f, 240.0f}) == 2u);
    CHECK(lights[0].x == doctest::Approx(224.0f));
    CHECK(lights[0].view_z == doctest::Approx(2.0f));
    CHECK(lights[0].radius == doctest::Approx(radius * 2.0f));
    CHECK(lights[1].x == doctest::Approx(192.0f));
    CHECK(lights[1].view_z == doctest::Approx(7.0f));
    pool.UpdateCamera(&closer, &past, false);
    REQUIRE(pool.FillParticleLights(lights, Vec2{320.0f, 240.0f}) == 1u);
    CHECK(lights[0].view_z == 7.0f);
    pool.UpdateCamera(&past, &start, false);
    REQUIRE(pool.FillParticleLights(lights, Vec2{320.0f, 240.0f}) == 2u);
    CHECK(lights[0].x == doctest::Approx(192.0f));
    CHECK(lights[0].view_z == doctest::Approx(4.0f));
}

TEST_CASE("renderer: spawned weather follows quaternion pitch with simulation paused") {
    Renderer r;
    if (!r.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;
    RenderFrameOutput frame{};
    frame.environment.hd_lighting = true;
    frame.environment.weather_kind = static_cast<u8>(WeatherPreset::Dust);
    frame.environment.weather_intensity = 0.30f;
    frame.camera = MakeCam(1.0f, 0.05f, 100.0f);
    frame.camera.focal_length = 2.0f;
    const auto pitch = [&](f32 angle) {
        frame.camera.rotation = {std::sin(-0.5f * angle), 0.0f, 0.0f, std::cos(-0.5f * angle)};
        REQUIRE(r.Draw(frame, 320u, 240u));
    };
    auto& pool = r.WeatherParticles();
    pool.Seed(7u);
    pitch(0.48f);
    r.StepVisualFx(0.5f);
    std::array<WeatherParticleVertex, 16u * kVerticesPerWeatherParticle> before{};
    decltype(before) after{};
    const usize count = pool.FillParticleVertices(before, 320.0f, 240.0f);
    REQUIRE(count >= kVerticesPerWeatherParticle);
    const auto* const dust = std::find_if(before.data(), before.data() + count, [](const auto& v) {
        return v.kind == static_cast<f32>(ParticleKind::DesertSand);
    });
    REQUIRE(dust != before.data() + count);
    const auto first = static_cast<usize>(dust - before.data());
    pitch(0.58f);
    REQUIRE(pool.FillParticleVertices(after, 320.0f, 240.0f) == count);
    CHECK(std::abs(after[first].y - before[first].y) > 1.0f);
    pitch(0.48f);
    REQUIRE(pool.FillParticleVertices(after, 320.0f, 240.0f) == count);
    for (usize i = 0; i < count; ++i) {
        CHECK(std::abs(after[i].x - before[i].x) < 0.01f);
        CHECK(std::abs(after[i].y - before[i].y) < 0.01f);
    }
}

TEST_CASE("renderer: weather scroll and yaw leave the projected scene and vanilla control unchanged") {
    Renderer r;
    if (!r.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;
    r.SetPostConfig(MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp));
    RenderFrameOutput frame{};
    frame.camera = MakeCam(1.0f, 0.05f, 100.0f);
    frame.camera.focal_length = 2.0f;
    frame.clear_color = {0, 0, 0, 1};
    auto& marker = frame.world_sprites.emplace_back();
    marker.world_space = true;
    marker.position = {0.0f, 0.0f, 0.0f};
    marker.pivot = {0.5f, 0.5f};
    marker.size = {0.12f, 0.12f};
    marker.color = {1, 1, 1, 1};
    const fixtures::TemporaryDirectory tmp;
    const auto vanilla = CaptureFrame(r, tmp, "vanilla.png", frame);
    REQUIRE(PixelRgbSum(vanilla, 80u, 60u) > 0);
    auto& motion = frame.vfx_cues.emplace_back();
    motion.kind = ENGINE_VFX_CUE_KIND_WEATHER_MOTION;
    motion.target_x = 320.0f;
    motion.target_y = 240.0f;
    motion.x = 100.0f;
    motion.y = 50.0f;
    const auto control = CaptureFrame(r, tmp, "vanilla-motion.png", frame);
    CHECK((control.rgba8 == vanilla.rgba8));

    frame.environment.hd_lighting = true;
    ++frame.camera.cut_epoch;
    const auto start = CaptureFrame(r, tmp, "scene.png", frame);
    auto& pool = r.WeatherParticles();
    REQUIRE(pool.ActiveCount() == 0u);
    motion.x += 8.0f;
    motion.z = 0.25f;
    const auto scrolled = CaptureFrame(r, tmp, "scene-motion.png", frame);
    CHECK((start.rgba8 == scrolled.rgba8));
    REQUIRE(pool.ActiveCount() == 0u);

    REQUIRE(pool.Emit({.kind = ParticleKind::RainSplash, .count = 1u, .spread_x = 0.0f, .spread_y = 0.0f}) == 1u);
    const auto position = [&] {
        REQUIRE(r.Draw(frame, 320u, 240u));
        std::array<WeatherParticleVertex, kVerticesPerWeatherParticle> vertices{};
        REQUIRE(pool.FillParticleVertices(vertices, 320.0f, 240.0f) == vertices.size());
        return Vec2{vertices[0].x + vertices[2].x, vertices[0].y + vertices[2].y} * 0.5f;
    };
    const Vec2 original = position();
    motion.x += 20.0f;
    motion.y -= 10.0f;
    const Vec2 moved = position();
    CHECK(moved.x == doctest::Approx(original.x - 14.4f));
    CHECK(moved.y == doctest::Approx(original.y + 7.2f));
    CHECK(position() == moved);
    motion.z += 0.20f;
    CHECK(std::abs(position().x - moved.x) > 5.0f);
    motion.z -= 0.20f;
    CHECK(position().x == doctest::Approx(moved.x));
    ++frame.camera.cut_epoch;
    motion.x += 40.0f;
    CHECK(position().x == doctest::Approx(moved.x));
    frame.vfx_cues.clear();
    CHECK(position().x == doctest::Approx(moved.x));
}

TEST_CASE("lighting: world camera anchor reconstruction and particle camera parallax stay world-locked") {
    // 1. Moving camera / sailing boat across a fixed world water tile keeps reconstructed world XZ invariant.
    constexpr f32 kFocusDepth = 0.7037037f; // depth_scale == 1.0 at mix(0.78, 1.32, (d - 0.5) * 2)
    const auto cam_t0 = MakeCam(12.0f, 0.1f, 200.0f, {20.0f, 0.0f, 40.0f});
    const auto cam_t1 = MakeCam(12.0f, 0.1f, 200.0f, {22.0f, 0.0f, 38.0f});
    const auto basis0 = BuildWorldCameraBasis(cam_t0, {1280u, 720u});
    const auto basis1 = BuildWorldCameraBasis(cam_t1, {1280u, 720u});
    const auto anchor0 = BuildWorldCameraAnchor(basis0.target, basis0.right, basis0.forward, basis0.distance,
                                                basis0.half_focal_x, basis0.half_focal_y);
    const auto anchor1 = BuildWorldCameraAnchor(basis1.target, basis1.right, basis1.forward, basis1.distance,
                                                basis1.half_focal_x, basis1.half_focal_y);
    REQUIRE((anchor0.valid && anchor1.valid));

    const Vec2 world_at_center_t0 = ReconstructWorldSurfaceXZ({0.5f, 0.5f}, kFocusDepth, anchor0);
    // Boat moves +2 along right_xz and +2 along forward_xz -> fixed tile shifts opposite in screen UV.
    const Vec2 shifted_uv{0.5f - (2.0f / anchor1.world_span.x), 0.5f + (2.0f / anchor1.world_span.y)};
    const Vec2 world_same_tile_t1 = ReconstructWorldSurfaceXZ(shifted_uv, kFocusDepth, anchor1);
    CHECK(world_same_tile_t1.x == doctest::Approx(world_at_center_t0.x).epsilon(1e-3f));
    CHECK(world_same_tile_t1.y == doctest::Approx(world_at_center_t0.y).epsilon(1e-3f));

    // Fixed screen UV at t1 samples a DIFFERENT world coordinate once the boat moves (not stuck to viewport glass).
    const Vec2 world_at_center_t1 = ReconstructWorldSurfaceXZ({0.5f, 0.5f}, kFocusDepth, anchor1);
    CHECK(world_at_center_t1.x != doctest::Approx(world_at_center_t0.x));
    CHECK(world_at_center_t1.y != doctest::Approx(world_at_center_t0.y));

    // 2. WeatherParticlePool::ApplyCameraParallax moves foreground > midground and ignores camera-cut jumps.
    WeatherParticlePool pool{};
    pool.Seed(7u);
    ParticleEmitParams particle{
        .kind = ParticleKind::Snow, .count = 1u, .spread_x = 0.0f, .spread_y = 0.0f, .speed = 0.0f, .life_sec = 4.0f};
    REQUIRE(pool.Emit(particle) == 1u);
    particle.layer = ParticleLayer::EffectFront;
    REQUIRE(pool.Emit(particle) == 1u);
    particle.kind = ParticleKind::ArcaneSpark;
    REQUIRE(pool.Emit(particle) == 1u);
    pool.Step(0.1f, WeatherPreset::Clear, 0.0f);
    std::array<WeatherParticleVertex, 3u * kVerticesPerWeatherParticle> before{};
    decltype(before) after{};
    REQUIRE(pool.FillParticleVertices(before, 320.0f, 240.0f) == before.size());

    pool.ApplyCameraParallax(0.05f, -0.02f);
    REQUIRE(pool.FillParticleVertices(after, 320.0f, 240.0f) == after.size());
    const f32 mid_dx = before[0].x - after[0].x;
    const f32 front_dx = before[4].x - after[4].x;
    CHECK(mid_dx > 5.0f);
    CHECK(front_dx > mid_dx);
    CHECK(after[4].y > before[4].y);
    CHECK((after[8].x == before[8].x && after[8].y == before[8].y));

    // Camera-cut jump (>= 0.25) is ignored cleanly.
    pool.ApplyCameraParallax(0.50f, 0.0f);
    decltype(before) after_cut{};
    REQUIRE(pool.FillParticleVertices(after_cut, 320.0f, 240.0f) == after_cut.size());
    CHECK(after_cut[0].x == doctest::Approx(after[0].x));
}

TEST_CASE(
    "shadows_and_extensions: terrain DrawMeta isolation, camera-aligned stitching, altitude detach, and FX priority") {
    const ankerl::unordered_dense::map<u64, WorldTextureSlot> empty_tex{};
    SceneEnvironment env{};
    env.hd_lighting = true;
    env.sun_direction = {0.8f, 0.5f, 0.2f};
    env.sun_color = {1.0f, 0.96f, 0.90f, 1.0f};
    const auto post = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    VisualFxSystem fx{};
    WeatherParticlePool pool{};
    const auto lighting = BuildWorldLightingState(env, post, fx, pool, {320u, 240u}, 1.0f);

    // 1. Retained terrain DrawMeta handles 0, 1 (render_class Terrain/Water) must never hijack actor sprite shadows,
    //    while alpha==0 dying sprites emit zero shadow quads.
    {
        RenderFrameOutput frame{};
        frame.camera = MakeCam(10.0f, 0.1f, 100.0f, {0.0f, 0.0f, 0.0f});
        contract::DrawMeta terrain_meta{};
        terrain_meta.struct_size = static_cast<u32>(sizeof(contract::DrawMeta));
        terrain_meta.draw_id = 0u;
        terrain_meta.render_class = 1u; // Terrain
        frame.draw_meta.push_back(terrain_meta);
        contract::DrawMeta water_meta{};
        water_meta.struct_size = static_cast<u32>(sizeof(contract::DrawMeta));
        water_meta.draw_id = 1u;
        water_meta.render_class = 5u; // Water
        frame.draw_meta.push_back(water_meta);

        SceneSprite actor{};
        actor.world_space = true;
        actor.position = {0.0f, 0.0f, 0.0f};
        actor.size = {2.0f, 2.5f};
        actor.pivot = {0.5f, 1.0f};
        actor.color = {1.0f, 1.0f, 1.0f, 1.0f};
        actor.texture_id = 500u;
        actor.layer = 2u;
        frame.world_sprites.push_back(actor);

        SceneSprite actor_second = actor;
        actor_second.position = {2.0f, 0.0f, 0.0f};
        actor_second.texture_id = 501u;
        frame.world_sprites.push_back(actor_second);

        const auto basis = BuildWorldCameraBasis(frame.camera, {320u, 240u});
        Scene live_scene{};
        AppendWorldGeometryWithBasis(live_scene, frame, basis, true, empty_tex, &lighting, nullptr);
        CHECK(!live_scene.quad_vertices.empty());

        RenderFrameOutput faded_frame = frame;
        faded_frame.world_sprites[0].color.w = 0.0f;
        faded_frame.world_sprites[1].color.w = 0.0f;
        Scene faded_scene{};
        AppendWorldGeometryWithBasis(faded_scene, faded_frame, basis, true, empty_tex, &lighting, nullptr);
        CHECK(faded_scene.quad_vertices.empty());

        // Typed mesh tags (1<<62 retained, 1<<61 dynamic) + 1:1 typed sprite tags (1<<60 actor + effect overlay):
        // actor receives grounded shadow while EFFECT overlay produces zero shadow quads.
        RenderFrameOutput typed_frame{};
        typed_frame.camera = frame.camera;
        contract::DrawMeta retained_m{};
        retained_m.struct_size = static_cast<u32>(sizeof(contract::DrawMeta));
        retained_m.draw_id = (1ULL << 62u) | 1u;
        retained_m.render_class = 1u; // Terrain
        typed_frame.draw_meta.push_back(retained_m);
        contract::DrawMeta actor_m{};
        actor_m.struct_size = static_cast<u32>(sizeof(contract::DrawMeta));
        actor_m.draw_id = (1ULL << 60u) | 1u;
        actor_m.render_class = 3u; // Actor
        actor_m.flags = contract::kDrawMetaFlagGrounded;
        actor_m.support_y = 0.0f;
        typed_frame.draw_meta.push_back(actor_m);
        contract::DrawMeta overlay_m{};
        overlay_m.struct_size = static_cast<u32>(sizeof(contract::DrawMeta));
        overlay_m.draw_id = (1ULL << 60u) | (1ULL << 58u) | 1u;
        overlay_m.render_class = 4u; // Effect (non-casting overlay)
        typed_frame.draw_meta.push_back(overlay_m);

        typed_frame.world_sprites.push_back(actor);
        typed_frame.world_sprites.push_back(actor_second);
        Scene typed_scene{};
        AppendWorldGeometryWithBasis(typed_scene, typed_frame, basis, true, empty_tex, &lighting, nullptr);
        // Exactly 1 actor casts shadows (identical vertex count to 1-actor baseline; EFFECT overlay casts 0).
        RenderFrameOutput one_actor_frame{};
        one_actor_frame.camera = frame.camera;
        one_actor_frame.world_sprites.push_back(actor);
        one_actor_frame.draw_meta.push_back(actor_m);
        Scene one_actor_scene{};
        AppendWorldGeometryWithBasis(one_actor_scene, one_actor_frame, basis, true, empty_tex, &lighting, nullptr);
        REQUIRE(!one_actor_scene.quad_vertices.empty());
        CHECK(typed_scene.quad_vertices.size() == one_actor_scene.quad_vertices.size());
        Scene unrelated{};
        unrelated.explicit_shadow_ids.insert(overlay_m.draw_id);
        AppendWorldGeometryWithBasis(unrelated, typed_frame, basis, true, empty_tex, &lighting, nullptr);
        CHECK(unrelated.quad_vertices.size() == one_actor_scene.quad_vertices.size());
        Scene overridden{};
        overridden.explicit_shadow_ids.insert(actor_m.draw_id);
        AppendWorldGeometryWithBasis(overridden, typed_frame, basis, true, empty_tex, &lighting, nullptr);
        CHECK(overridden.quad_vertices.empty());

        // The first actor sharing a texture payload outranks an exact overlay, even after an in-place ID change.
        overlay_m.draw_id = actor.texture_id;
        constexpr u64 kActorVariant = kSpriteDrawIdTag | (1ULL << 58u);
        actor_m.draw_id = kActorVariant | actor.texture_id;
        one_actor_frame.draw_meta = {overlay_m, actor_m};
        REQUIRE(one_actor_scene.Geometry(one_actor_frame, {}));
        AppendWorldGeometryWithBasis(one_actor_scene, one_actor_frame, basis, true, empty_tex, &lighting);
        REQUIRE(!one_actor_scene.quad_vertices.empty());
        one_actor_frame.draw_meta.back().draw_id = kActorVariant | actor_second.texture_id;
        REQUIRE(one_actor_scene.Geometry(one_actor_frame, {}));
        AppendWorldGeometryWithBasis(one_actor_scene, one_actor_frame, basis, true, empty_tex, &lighting);
        CHECK(one_actor_scene.quad_vertices.empty());
    }

    // 2. Mirrored (mirror flag + reversed UV) sprite extensions stitch coplanar in camera-aligned space under yaw,
    //    and inherit_shadow=false attachments do not widen shadow bounds.
    {
        constexpr StrView kExtJson = R"json({
            "schema": 2,
            "areas": [9],
            "tiles": [
                {
                    "id": "wing_right",
                    "op": "attach",
                    "layer": "front",
                    "parent_joint": {"u": 0, "v": 0, "size": 16},
                    "rel_x": 16,
                    "rel_y": 0,
                    "w": 16,
                    "h": 16,
                    "file_1x": "wing_r.png",
                    "file_4x": "wing_r_4x.png"
                },
                {
                    "id": "aura_glow",
                    "op": "attach",
                    "layer": "front",
                    "parent_joint": {"u": 0, "v": 0, "size": 16},
                    "rel_x": 48,
                    "rel_y": 0,
                    "w": 16,
                    "h": 16,
                    "material": {"inherit_shadow": false},
                    "file_1x": "aura.png",
                    "file_4x": "aura_4x.png"
                }
            ]
        })json";
        auto mount = io::MakeMemoryMount({{"media/sprite_extensions/p/extensions.json", fixtures::ToBytes(kExtJson)}});
        REQUIRE(mount.has_value());
        io::Vfs vfs;
        vfs.Add(*mount);
        modding::SpriteExtensionRegistry reg{};
        REQUIRE(reg.LoadFromVfs(vfs).has_value());

        RenderFrameOutput yaw_frame{};
        yaw_frame.camera = MakeCam(10.0f, 0.1f, 100.0f, {0.0f, 0.0f, 0.0f});
        yaw_frame.camera.angles = {-0.35f, 0.0f, 0.785398f}; // 45 deg yaw + pitch
        SceneSprite sp{};
        sp.world_space = true;
        sp.position = {0.0f, 0.0f, 0.0f};
        sp.size = {2.0f, 2.5f};
        sp.pivot = {0.5f, 1.0f};
        sp.uv_min = {1.0f, 0.0f}; // Reversed UVs flip X without setting mirror=true
        sp.uv_max = {0.0f, 1.0f};
        sp.texture_id = 900u;
        sp.layer = 2u;
        sp.joint_size = 16u;
        sp.area_id = 9u;
        yaw_frame.world_sprites.push_back(sp);

        const auto yaw_basis = BuildWorldCameraBasis(yaw_frame.camera, {320u, 240u});
        const SpriteCompositionContext ctx{.registry = &reg, .area_id = 9u, .anim_time_sec = 0.0};
        Scene yaw_scene{};
        AppendWorldGeometryWithBasis(yaw_scene, yaw_frame, yaw_basis, true, empty_tex, &lighting, &ctx);
        REQUIRE(yaw_scene.projected_sprites.size() == 3u);

        const ProjectedSprite& parent_sp = yaw_scene.projected_sprites[0];
        const ProjectedSprite& wing_sp = yaw_scene.projected_sprites[1];
        // Reversed-UV flip moves rel_x=+16 wing cleanly to flush LEFT edge of parent, coplanar in Z.
        CHECK(wing_sp.tr.x == doctest::Approx(parent_sp.tl.x).epsilon(1e-3f));
        CHECK(wing_sp.tl.z == doctest::Approx(parent_sp.tl.z).epsilon(1e-4f));
        CHECK(wing_sp.bl.y == doctest::Approx(parent_sp.bl.y).epsilon(1e-3f));
        // aura_glow has inherit_shadow=false, so shadow_meta records inherit_shadow==false.
        CHECK_FALSE(yaw_scene.projected_sprite_meta[2].inherit_shadow);

        // Separate sources can share a texture and extension pack, each with a single independent shadow.
        auto other = sp;
        other.position.x += 1.0f;
        yaw_frame.world_sprites.push_back(other);
        Scene pair{};
        AppendWorldGeometryWithBasis(pair, yaw_frame, yaw_basis, true, empty_tex, &lighting, &ctx);
        REQUIRE(!yaw_scene.quad_vertices.empty());
        CHECK(pair.quad_vertices.size() == 2u * yaw_scene.quad_vertices.size());
    }

    // 3. Airborne altitude detaches directional cast down-light + fades contact, camera yaw rotates sun cast,
    //    and local light radius scales uniformly by viewport height across 16:9 widescreen.
    {
        Scene grounded_s{};
        Scene airborne_s{};
        EmitCharacterShadowQuads(grounded_s,
                                 CharacterShadowQuadParams{.foot_px = {160.0f, 120.0f},
                                                           .radius_px = 12.0f,
                                                           .height_px = 32.0f,
                                                           .viewport = {320u, 240u},
                                                           .cast_radius_px = 12.0f,
                                                           .altitude = 0.0f},
                                 lighting);
        EmitCharacterShadowQuads(airborne_s,
                                 CharacterShadowQuadParams{.foot_px = {160.0f, 120.0f},
                                                           .radius_px = 12.0f,
                                                           .height_px = 32.0f,
                                                           .viewport = {320u, 240u},
                                                           .cast_radius_px = 12.0f,
                                                           .altitude = 2.5f},
                                 lighting);
        // At altitude=2.5, grounded contact ellipse fades below threshold -> fewer shadow vertices than grounded.
        REQUIRE(!airborne_s.quad_vertices.empty());
        CHECK(airborne_s.quad_vertices.size() < grounded_s.quad_vertices.size());

        WorldLightingState yawed_l = lighting;
        yawed_l.camera_anchor =
            BuildWorldCameraAnchor({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {-1.0f, 0.0f, 0.0f}, 10.0f, 1.0f, 1.0f);
        const auto sh_yaw0 = SolveCharacterShadow({160.0f, 120.0f}, 12.0f, 32.0f, lighting);
        const auto sh_yaw90 = SolveCharacterShadow({160.0f, 120.0f}, 12.0f, 32.0f, yawed_l);
        CHECK(std::abs(sh_yaw0.cast_dir_2d.x - sh_yaw90.cast_dir_2d.x) > 0.3f);

        VisualFxSystem aspect_fx{};
        REQUIRE(aspect_fx.SubmitLocalLight({.position = {160.0f, 120.0f, 0.0f},
                                            .radius = 60.0f,
                                            .linear_color = {1.0f, 0.85f, 0.65f},
                                            .intensity = 1.0f,
                                            .source_id = 1u,
                                            .active = true}));
        const auto lit_43 = BuildWorldLightingState(env, post, aspect_fx, pool, {320u, 240u}, 0.0f);
        const auto lit_169 = BuildWorldLightingState(env, post, aspect_fx, pool, {426u, 240u}, 0.0f);
        REQUIRE((lit_43.local_light_count == 1u && lit_169.local_light_count == 1u));
        CHECK(lit_169.local_lights[0].screen_radius == doctest::Approx(lit_43.local_lights[0].screen_radius));
    }

    // 4. SecondaryAccent FX lights never evict PersistentWorld lights, and upsert prevents slot duplication.
    {
        VisualFxSystem prio_fx{};
        for (u32 i = 1u; i <= static_cast<u32>(kMaxLocalLightSlots); ++i) {
            REQUIRE(prio_fx.SubmitLocalLight({.position = {10.0f * static_cast<f32>(i), 100.0f, 0.0f},
                                              .radius = 40.0f,
                                              .linear_color = {1.0f, 0.8f, 0.4f},
                                              .intensity = 0.25f,
                                              .source_id = i,
                                              .priority = LightPriorityTier::PersistentWorld,
                                              .active = true}));
        }
        // Re-submitting an existing persistent world light upserts in place.
        CHECK(prio_fx.SubmitLocalLight({.position = {20.0f, 100.0f, 0.0f},
                                        .radius = 48.0f,
                                        .linear_color = {1.0f, 0.8f, 0.4f},
                                        .intensity = 0.50f,
                                        .source_id = 1u,
                                        .priority = LightPriorityTier::PersistentWorld,
                                        .active = true}));
        CHECK(prio_fx.ActiveLocalLightCount() == kMaxLocalLightSlots);
        // Bright transient SecondaryAccent impulse must NOT evict any PersistentWorld light.
        CHECK_FALSE(prio_fx.SubmitLocalLight({.position = {160.0f, 120.0f, 0.0f},
                                              .radius = 60.0f,
                                              .linear_color = {1.0f, 0.1f, 0.1f},
                                              .intensity = 5.0f,
                                              .source_id = 999u,
                                              .priority = LightPriorityTier::SecondaryAccent,
                                              .active = true}));
        for (const auto& slot : prio_fx.LocalLights()) {
            CHECK(slot.priority == LightPriorityTier::PersistentWorld);
        }
    }

    // 5. Temporal shadow smoother maintains 1 stable entry across per-frame animated texture_id swaps.
    {
        Scene anim_scene{};
        RenderFrameOutput f{};
        f.camera = MakeCam(10.0f, 0.1f, 100.0f, {0.0f, 0.0f, 0.0f});
        SceneSprite sp{};
        sp.world_space = true;
        sp.position = {0.0f, 0.0f, 0.0f};
        sp.size = {2.0f, 2.5f};
        sp.pivot = {0.5f, 1.0f};
        sp.layer = 2u;
        f.world_sprites.push_back(sp);
        const auto basis = BuildWorldCameraBasis(f.camera, {320u, 240u});
        for (u32 step = 0u; step < 5u; ++step) {
            f.world_sprites[0].texture_id = 1000u + step;
            WorldLightingState step_l = lighting;
            step_l.anim_time_sec = 0.05f * static_cast<f32>(step + 1u);
            AppendWorldGeometryWithBasis(anim_scene, f, basis, true, empty_tex, &step_l, nullptr);
        }
        CHECK(anim_scene.shadow_smoother.ActiveCount() == 1u);
    }

    // 6. DisplayCadence 144Hz/VRR present tolerance scaling & single-frame transient wake jitter resilience.
    {
        const f64 tol_60 = DisplayCadence::PresentToleranceSec(1.0 / 60.0);
        const f64 tol_120 = DisplayCadence::PresentToleranceSec(1.0 / 120.0);
        const f64 tol_144 = DisplayCadence::PresentToleranceSec(1.0 / 144.0);
        const f64 tol_240 = DisplayCadence::PresentToleranceSec(1.0 / 240.0);
        CHECK(tol_60 == doctest::Approx(0.0015));
        CHECK(tol_120 == doctest::Approx((1.0 / 120.0) / 6.0));
        CHECK(tol_144 == doctest::Approx((1.0 / 144.0) / 6.0));
        CHECK(tol_240 == doctest::Approx((1.0 / 240.0) / 6.0));
        CHECK((tol_144 < tol_60 && tol_240 < tol_144));

        DisplayCadence cad{};
        cad.Reset(144.0);
        const f64 nominal_144 = 1.0 / 144.0;
        for (u32 i = 0u; i < 6u; ++i) cad.ObservePresentInterval(nominal_144, 144.0, false);
        CHECK(cad.EffectivePeriodSec() == doctest::Approx(nominal_144));
        CHECK(cad.ShouldSkipIdlePresent(0.0010));
        CHECK_FALSE(cad.ShouldSkipIdlePresent(0.0014)); // 1.4ms would skip at fixed 1.5ms, must NOT skip at 144Hz!

        // Single bounded transient OS wake jitter spike does not drop 144Hz fixed cadence lock.
        cad.ObservePresentInterval(nominal_144 + 0.0022, 144.0, false);
        CHECK(cad.EffectivePeriodSec() == doctest::Approx(nominal_144));
        cad.ObservePresentInterval(nominal_144, 144.0, false);
        CHECK(cad.EffectivePeriodSec() == doctest::Approx(nominal_144));
    }
}

void CheckCascadeCoverage(const ShadowCameraView& view, const WorldLightingState& state) {
    auto tall = view;
    tall.caster_near = -512.0f;
    const auto extended = BuildShadowCascadeHostUniforms(tall, state, 2048u, true);
    for (usize i = 0; i < extended.cascades.size(); ++i) {
        const auto& c = extended.cascades[i];
        const auto& z = c.light_view_proj[2];
        const f32 scale = core::math::Length(Vec3{z.x, z.y, z.z});
        CHECK(z.w + tall.caster_near * scale > 0.0f);
        CHECK(c.bias_and_pcf.z / scale == doctest::Approx(0.25f * c.split_depths_and_texel.z));
        const f32 start = c.split_depths_and_texel.x - (i ? extended.cascades[i - 1].split_depths_and_texel.w : 0.0f);
        for (f32 depth : {start, c.split_depths_and_texel.y}) {
            for (f32 sign_x : {-1.0f, 1.0f})
                for (f32 sign_y : {-1.0f, 1.0f}) {
                    const Vec3 point = view.eye + (view.forward + view.right * (sign_x / view.focal_x) +
                                                   view.up * (sign_y / view.focal_y)) *
                                                      depth;
                    for (usize axis : {0u, 1u}) {
                        const auto& row = c.light_view_proj[axis];
                        CHECK(std::abs(core::math::Dot(Vec3{row.x, row.y, row.z}, point) + row.w) <=
                              1.0f - 16.0f / 1024.0f);
                    }
                }
        }
    }
}

TEST_CASE("lighting_and_shadows_s3: 32/64 local lights, live 3D shadow atlas, and runtime slang hot-reload") {
    // 1. 32 and 64 local lights flow cleanly into WorldLightingState & UnifiedSceneHdUniforms without truncation.
    {
        SceneEnvironment env{};
        env.hd_lighting = true;
        const auto post = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
        WeatherParticlePool empty_pool{};

        for (const u32 count : {32u, 64u}) {
            VisualFxSystem fx{};
            fx.SetViewportSize(320.0f, 240.0f);
            for (u32 i = 0u; i < count; ++i) {
                const f32 x = 20.0f + 280.0f * (static_cast<f32>(i) / static_cast<f32>(count));
                const f32 y = 40.0f + 160.0f * (static_cast<f32>(i % 8u) / 7.0f);
                REQUIRE(fx.SubmitLocalLight({.position = {x, y, 0.0f},
                                             .radius = 48.0f,
                                             .linear_color = {0.9f, 0.6f, 0.25f},
                                             .intensity = 1.0f + 0.02f * static_cast<f32>(i),
                                             .source_id = 1000u + i,
                                             .active = true}));
            }
            const auto state = BuildWorldLightingState(env, post, fx, empty_pool, {320u, 240u}, 0.0f);
            CHECK(state.local_light_count == count);
            const auto ubo = BuildUnifiedSceneHdUniforms(state, true);
            for (u32 i = 0u; i < count; ++i) {
                CHECK(ubo.local_pos_rad[i].w > 0.0f);
                CHECK(ubo.local_col_int[i].w > 0.0f);
            }
            for (u32 i = count; i < kMaxUnifiedLocalLights; ++i) {
                CHECK(ubo.local_col_int[i].w == 0.0f);
            }
        }
    }

    // 2. ShadowCascadeHostUniforms: cascade splits, texel-snapping, and strict --vanilla bypass.
    {
        SceneEnvironment env{};
        env.hd_lighting = true;
        env.sun_direction = {0.4f, 0.8f, 0.45f};
        env.sun_color = {1.0f, 0.98f, 0.92f, 1.0f};
        const auto post = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
        const VisualFxSystem fx{};
        WeatherParticlePool pool{};
        const auto state = BuildWorldLightingState(env, post, fx, pool, {320u, 240u}, 0.0f);

        const ShadowCameraView view{
            .eye = {0.0f, 6.0f, 12.0f},
            .right = {1.0f, 0.0f, 0.0f},
            .up = {0.0f, 0.8944f, -0.4472f},
            .forward = {0.0f, -0.4472f, -0.8944f},
            .focal_x = 1.6f,
            .focal_y = 2.1333f,
            .near_plane = 0.1f,
            .far_plane = 100.0f,
        };
        const auto enabled = BuildShadowCascadeHostUniforms(view, state, 2048u, true);
        CHECK(enabled.light_dir_and_count.w == doctest::Approx(4.0f));
        CHECK(enabled.shadow_params.w > 0.0f);
        CHECK(enabled.shadow_params.y == doctest::Approx(1.0f / 2048.0f));
        CHECK((enabled.cascades[0].split_depths_and_texel.y > enabled.cascades[0].split_depths_and_texel.x &&
               enabled.cascades[1].split_depths_and_texel.y > enabled.cascades[0].split_depths_and_texel.y &&
               enabled.cascades[2].split_depths_and_texel.y > enabled.cascades[1].split_depths_and_texel.y &&
               enabled.cascades[3].split_depths_and_texel.y > enabled.cascades[2].split_depths_and_texel.y));

        CHECK(enabled.cascades.back().split_depths_and_texel.y == view.far_plane);
        CheckCascadeCoverage(view, state);
        const auto vanilla_bypass = BuildShadowCascadeHostUniforms(view, state, 2048u, false);
        CHECK(vanilla_bypass.light_dir_and_count.w == 0.0f);
        CHECK(vanilla_bypass.shadow_params.w == 0.0f);

        // Compact-scale frustum (e.g. unprojected 0.05..0.71 field camera): scale-invariant splits,
        // fine texel resolution, and proportional blend margins (never floored at 0.5).
        const ShadowCameraView compact_view{
            .eye = {0.0f, 0.0f, 1.0f},
            .right = {1.0f, 0.0f, 0.0f},
            .up = {0.0f, 1.0f, 0.0f},
            .forward = {0.0f, 0.0f, -1.0f},
            .focal_x = 1.125f,
            .focal_y = 2.0f,
            .near_plane = 0.05f,
            .far_plane = 0.7071f,
        };
        const auto compact = BuildShadowCascadeHostUniforms(compact_view, state, 2048u, true);
        CHECK(compact.light_dir_and_count.w == doctest::Approx(4.0f));
        CHECK(std::bit_cast<u32>(compact.shadow_params.w) == 15u);
        CHECK(compact.cascades[0].split_depths_and_texel.x == doctest::Approx(0.05f));
        CHECK(compact.cascades[3].split_depths_and_texel.y == doctest::Approx(0.7071f));
        CHECK(compact.cascades[0].split_depths_and_texel.z < 0.001f);
        CHECK(compact.cascades[3].split_depths_and_texel.w < 0.1f);

        auto distant = compact_view;
        distant.eye = {10000.0f, 60.0f, 14000.0f};
        distant.forward = {-0.8f, 0.0f, -0.6f};
        distant.right = {0.6f, 0.0f, -0.8f};
        const auto rotated = BuildShadowCascadeHostUniforms(distant, state, 2048u, true);
        for (usize i = 0; i < rotated.cascades.size(); ++i) {
            CHECK(rotated.cascades[i].split_depths_and_texel.z == compact.cascades[i].split_depths_and_texel.z);
        }
    }

    // 3. Live GPU 3D shadow-map depth-atlas pass: elevated 3D caster darkens 3D receiver; --vanilla bypasses it.
    {
        Renderer r;
        if (r.Open(nullptr, nullptr, PresentationFilter::Nearest) && !r.Caps().is_software_rasterizer &&
            rhi::HasHdrTargetSupport(r.Caps()) && r.Caps().supports_depth_mrt &&
            (r.Caps().supports_sampled_depth || r.Caps().supports_r32_float)) {
            const fixtures::TemporaryDirectory tmp;
            RenderFrameOutput f{};
            f.camera = MakeCam(14.0f, 0.1f, 100.0f, {0.0f, 0.0f, 0.0f});
            f.camera.angles = {-0.55f, 0.0f, 0.0f};
            f.clear_color = {0.1f, 0.1f, 0.12f, 1.0f};
            f.environment.hd_lighting = true;
            f.environment.sun_direction = {0.8f, 0.6f, 0.1f};
            f.environment.sun_color = {1.0f, 0.98f, 0.94f, 1.0f};
            f.environment.ambient_color = {0.35f, 0.35f, 0.38f, 1.0f};

            // Large sunlit 3D ground plane at y=0.
            SceneMesh ground{};
            ground.layer = 1u;
            ground.vertices = {
                {.position = {-12.0f, 0.0f, -12.0f}, .uv = {0.0f, 0.0f}, .color = {0.8f, 0.8f, 0.8f, 1.0f}},
                {.position = {12.0f, 0.0f, -12.0f}, .uv = {1.0f, 0.0f}, .color = {0.8f, 0.8f, 0.8f, 1.0f}},
                {.position = {12.0f, 0.0f, 12.0f}, .uv = {1.0f, 1.0f}, .color = {0.8f, 0.8f, 0.8f, 1.0f}},
                {.position = {-12.0f, 0.0f, 12.0f}, .uv = {0.0f, 1.0f}, .color = {0.8f, 0.8f, 0.8f, 1.0f}},
            };
            ground.indices = {0u, 1u, 2u, 0u, 2u, 3u};
            f.world_meshes.push_back(ground);

            // Elevated 3D shadow caster roof above the center of the floor (y=3.0).
            SceneMesh caster{};
            caster.layer = 2u;
            caster.vertices = {
                {.position = {-1.8f, 3.0f, -1.8f}, .uv = {0.0f, 0.0f}, .color = {0.75f, 0.75f, 0.75f, 1.0f}},
                {.position = {1.8f, 3.0f, -1.8f}, .uv = {1.0f, 0.0f}, .color = {0.75f, 0.75f, 0.75f, 1.0f}},
                {.position = {1.8f, 3.0f, 1.8f}, .uv = {1.0f, 1.0f}, .color = {0.75f, 0.75f, 0.75f, 1.0f}},
                {.position = {-1.8f, 3.0f, 1.8f}, .uv = {0.0f, 1.0f}, .color = {0.75f, 0.75f, 0.75f, 1.0f}},
            };
            caster.indices = {0u, 1u, 2u, 0u, 2u, 3u};
            f.world_meshes.push_back(caster);

            Hd2dPostConfig lit_cfg = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
            lit_cfg.soft_shadows = LightingQuality::High;
            lit_cfg.ambient_occlusion = LightingQuality::Off;
            lit_cfg.contact_shadows = EffectIntensity::Off;
            lit_cfg.bloom.enabled = false;
            lit_cfg.vignette.enabled = false;
            lit_cfg.tonemap.mode = Hd2dTonemapMode::None;

            r.SetPostConfig(lit_cfg);
            const DecodedImage with_caster = CaptureFrame(r, tmp, "shadow3d_on.png", f);

            // A warm caster buffer must follow same-sized topology edits.
            CHECK(CaptureFrame(r, tmp, "shadow3d_warm.png", f).rgba8 == with_caster.rgba8);
            RenderFrameOutput collapsed = f;
            std::ranges::fill(collapsed.world_meshes.back().indices, 0u);
            const auto collapsed_caster = CaptureFrame(r, tmp, "shadow3d_collapsed.png", collapsed);

            // Remove caster to compare ground brightness under the shadow footprint.
            RenderFrameOutput f_no_caster = f;
            f_no_caster.world_meshes.pop_back();
            const DecodedImage without_caster = CaptureFrame(r, tmp, "shadow3d_off.png", f_no_caster);

            CHECK(collapsed_caster.rgba8 == without_caster.rgba8);

            // Screen-supported cells supply their own projection. The same geometry tagged
            // as an actor must not add another silhouette to the sun atlas.
            auto billboard = f;
            billboard.draw_meta.resize(2u);
            billboard.draw_meta[0].draw_id = (1ULL << 61u) | 1u;
            billboard.draw_meta[0].render_class = ENGINE_RENDER_CLASS_TERRAIN;
            billboard.draw_meta[1].draw_id = (1ULL << 61u) | 2u;
            billboard.draw_meta[1].render_class = ENGINE_RENDER_CLASS_ACTOR;
            billboard.draw_meta[1].flags = contract::kDrawMetaFlagScreenSupport;
            const auto actor = CaptureFrame(r, tmp, "billboard.png", billboard);
            // The oblique sun casts onto the left floor, clear of the visible roof.
            i32 max_shadow_drop = 0;
            i32 double_shadow = 0;
            for (u32 y = 55u; y < 105u; ++y) {
                for (u32 x = 25u; x < 65u; ++x) {
                    const i32 unshadowed = PixelRgbSum(without_caster, x, y);
                    max_shadow_drop = std::max(max_shadow_drop, unshadowed - PixelRgbSum(with_caster, x, y));
                    double_shadow = std::max(double_shadow, unshadowed - PixelRgbSum(actor, x, y));
                }
            }
            CHECK(max_shadow_drop > 8);
            CHECK(double_shadow == 0);

            // Strict --vanilla bypass disables 3D shadow atlas pass completely.
            Hd2dPostConfig vanilla_cfg = MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp);
            vanilla_cfg.soft_shadows = LightingQuality::Off;
            vanilla_cfg.ambient_occlusion = LightingQuality::Off;
            vanilla_cfg.contact_shadows = EffectIntensity::Off;
            vanilla_cfg.bloom.enabled = false;
            vanilla_cfg.vignette.enabled = false;
            vanilla_cfg.tonemap.mode = Hd2dTonemapMode::None;
            r.SetPostConfig(vanilla_cfg);
            const DecodedImage vanilla_img = CaptureFrame(r, tmp, "shadow3d_vanilla.png", f);
            CHECK(vanilla_img.width == 160u);
        }
    }

    // 4. Runtime .slang hot-reload: slangc -> spirv-opt -> spirv-val, atomic rollback on error, and .spv fallback.
    {
        const fixtures::TemporaryDirectory tmp;
        const std::filesystem::path shader_dir = tmp.Path() / "dev_shaders";
        const std::filesystem::path slang_dir = shader_dir / "slang";
        std::filesystem::create_directories(slang_dir);

        const StrView valid_slang = R"slang(
struct VsOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};
[shader("fragment")]
float4 main(VsOut input) : SV_Target0 {
    return float4(input.uv, 0.25, 1.0);
}
)slang";
        const StrView invalid_slang = R"slang(
[shader("fragment")]
float4 main() : SV_Target0 {
    return this_symbol_does_not_exist(1.0);
}
)slang";

        const std::filesystem::path valid_path = slang_dir / "hot_probe.frag.slang";
        {
            std::ofstream out(valid_path, std::ios::binary | std::ios::trunc);
            out.write(valid_slang.data(), static_cast<std::streamsize>(valid_slang.size()));
        }

        rhi::ShaderCache cache;
        if (cache.HasSlangCompiler()) {
            const auto compiled = cache.CompileOrLoad(rhi::ShaderCompileRequest{
                .shader_id = "hot_probe"_id,
                .source_path = valid_path.string(),
                .source_code = Str{valid_slang},
                .entry_point = "main",
                .target = rhi::ShaderTarget::SpirV,
                .stage = rhi::ShaderStage::Fragment,
                .language = rhi::ShaderLanguage::Slang,
                .include_dir = slang_dir.string(),
            });
            REQUIRE(compiled.has_value());
            CHECK(compiled->ir_blob.size() >= 20u);

            // Write compiled .spv beside the .slang file and verify cached .spv fallback when slangc is absent.
            const std::filesystem::path spv_path = slang_dir / "hot_probe.frag.spv";
            {
                std::ofstream spv_out(spv_path, std::ios::binary | std::ios::trunc);
                spv_out.write(reinterpret_cast<const char*>(compiled->ir_blob.data()),
                              static_cast<std::streamsize>(compiled->ir_blob.size()));
            }
            rhi::ShaderCache fallback_cache;
            fallback_cache.SetSlangCompilerPath("");
            CHECK_FALSE(fallback_cache.HasSlangCompiler());
            const auto fallback = fallback_cache.CompileOrLoad(rhi::ShaderCompileRequest{
                .shader_id = "hot_probe_fb"_id,
                .source_path = valid_path.string(),
                .source_code = Str{valid_slang},
                .entry_point = "main",
                .target = rhi::ShaderTarget::SpirV,
                .stage = rhi::ShaderStage::Fragment,
                .language = rhi::ShaderLanguage::Slang,
                .include_dir = slang_dir.string(),
                .spv_fallback_path = spv_path.string(),
            });
            REQUIRE(fallback.has_value());
            CHECK(fallback->ir_blob == compiled->ir_blob);

            // Renderer --shader-dir hot-reload + atomic rollback on invalid .slang edit.
            Renderer r;
            if (r.Open(nullptr, nullptr, PresentationFilter::Nearest, shader_dir.string().c_str())) {
                const u64 before_ok = r.ShaderReloadCount();
                CHECK(r.ReloadShaders(shader_dir.string().c_str()));
                CHECK(r.ShaderReloadCount() == before_ok + 1u);
                CHECK(r.LastShaderError().empty());

                // Corrupt the .slang file; ReloadShaders() must fail and atomically preserve live pipelines.
                {
                    std::ofstream bad_out(valid_path, std::ios::binary | std::ios::trunc);
                    bad_out.write(invalid_slang.data(), static_cast<std::streamsize>(invalid_slang.size()));
                }
                const u64 before_fail = r.ShaderReloadCount();
                CHECK_FALSE(r.ReloadShaders(shader_dir.string().c_str()));
                CHECK(r.ShaderReloadCount() == before_fail);
                CHECK_FALSE(r.LastShaderError().empty());

                RenderFrameOutput frame{};
                frame.quads.push_back({.x = 0.0f, .y = 0.0f, .w = 1.0f, .h = 1.0f, .rgba = {0.2f, 0.5f, 0.8f, 1.0f}});
                CHECK(r.Draw(frame, 160u, 120u));
            }
        }
    }
}

void CheckAuraPresentation() {
    aura::AuraPresentationTracker tracker;
    const sim::VfxCue raw_cue{
        .kind = aura::kVfxCueKindStatusAura,
        .motif_id = 0x12345u,
        .x = 0.5f,
        .y = 0.7f,
        .z = 1200.0f,
        .target_x = 1.25f,
        .target_y = 32.0f,
        .target_z = 0.0f,
        .intensity = 0.9f,
        .scale = 0.8f,
        .flags = aura::PackAuraCueFlags(0xFFE694u, 1u, false),
    };
    const auto decoded = aura::DecodeAuraCue(raw_cue);
    REQUIRE(decoded.valid);
    CHECK((decoded.owner_key == 0x12345u && decoded.kind == 1u && decoded.rgb24 == 0xFFE694u));

    std::array<aura::DecodedAuraCue, 1u> one{decoded};
    tracker.StepClock(0.20f, false);
    tracker.UpdateFrame(one, true, false);
    REQUIRE(tracker.ActiveCount() == 1u);
    CHECK(tracker.Slot(0u).envelope > 0.0f);
    CHECK(tracker.Slot(0u).envelope < 1.0f);
    for (int i = 0; i < 12; ++i) {
        tracker.StepClock(0.05f, false);
        tracker.UpdateFrame(one, true, false);
    }
    CHECK(tracker.Slot(0u).envelope == doctest::Approx(1.0f));

    // Sharp palette swap eases outgoing record down before swapping.
    auto swap_cue = decoded;
    swap_cue.kind = 5u;
    swap_cue.rgb24 = 0x68D858u;
    std::array<aura::DecodedAuraCue, 1u> swap_arr{swap_cue};
    tracker.StepClock(0.05f, false);
    tracker.UpdateFrame(swap_arr, true, false);
    CHECK(tracker.Slot(0u).kind == 1u);
    CHECK(tracker.Slot(0u).envelope < 1.0f);

    const f32 frozen_t = tracker.ClockSec();
    tracker.StepClock(0.05f, true);
    CHECK(tracker.ClockSec() == doctest::Approx(frozen_t));

    // Despawn (invisible owner) releases immediately.
    tracker.PruneInvisibleOwners();
    CHECK_FALSE(tracker.HasActive());
}

constexpr u32 kAuraOwnerKey = 0x000A'1234u;

RenderFrameOutput MakeAuraScene() {
    constexpr u64 kActorTexId = 9001u;
    constexpr u64 kWhiteTexId = 9002u;
    constexpr u64 kMeshBit = 1ULL << 61u;
    RenderFrameOutput frame{};
    frame.camera = MakeCam(1.0f, 0.05f, 100.0f);
    frame.camera.focal_length = 2.0f;
    frame.clear_color = {0.10f, 0.12f, 0.16f, 1.0f};
    frame.environment.hd_lighting = true;
    frame.environment.interior = true;
    frame.environment.tonemap = contract::kTonemapOriginal;
    frame.environment.ambient_color = {1.0f, 1.0f, 1.0f, 1.0f};
    frame.environment.sun_color = {1.0f, 1.0f, 1.0f, 1.0f};
    frame.environment.presentation_phase = 2u; // Battle

    // The opaque 8 by 10 core leaves transparent margins for the aura.
    auto& actor = frame.textures.emplace_back(MakeSolidTexture(kActorTexId, 1u, byte{0}, 16u));
    constexpr std::array kPigment{byte{180}, byte{140}, byte{100}, byte{255}};
    for (u32 y = 3u; y < 13u; ++y) {
        for (u32 x = 4u; x < 12u; ++x) {
            std::ranges::copy(kPigment, actor.rgba8.data() + (y * actor.width + x) * 4u);
        }
    }
    frame.textures.push_back(MakeSolidTexture(kWhiteTexId, 1u, byte{255}));

    const auto plane = [&](Vec4 bounds, f32 depth, Vec4 tint, u64 texture, u32 layer) -> contract::DrawMeta& {
        auto& mesh = frame.world_meshes.emplace_back();
        mesh.texture_id = texture;
        mesh.layer = layer;
        const auto vertex = [&](f32 x, f32 y, Vec2 uv) {
            const Vec3 position{(x - 0.5f) * depth / 0.75f, (0.5f - y) * depth, 1.0f - depth};
            return SceneVertex{position, uv, tint};
        };
        mesh.vertices = {
            vertex(bounds.x, bounds.y, {0, 0}),
            vertex(bounds.z, bounds.y, {1, 0}),
            vertex(bounds.x, bounds.w, {0, 1}),
            vertex(bounds.z, bounds.w, {1, 1}),
        };
        mesh.indices = {0u, 1u, 2u, 2u, 1u, 3u};
        auto& meta = frame.draw_meta.emplace_back();
        meta.struct_size = sizeof(meta);
        meta.flags = contract::kDrawMetaFlagNoBloom;
        return meta;
    };
    auto& backdrop = plane({0, 0, 1, 1}, 2.0f, {0.55f, 0.55f, 0.60f, 1.0f}, kWhiteTexId, 2u);
    backdrop.draw_id = kMeshBit | 1u;
    backdrop.render_class = static_cast<u8>(contract::RenderClass::Terrain);
    backdrop.flags |= contract::kDrawMetaFlagShadowReceiver;
    auto& sprite = plane({0.40f, 0.30f, 0.60f, 0.70f}, 1.5f, Vec4{1.0f}, kActorTexId, 3u);
    sprite.draw_id = kMeshBit | (static_cast<u64>(kAuraOwnerKey) << 32u);
    sprite.render_class = static_cast<u8>(contract::RenderClass::Actor);
    sprite.flags |= contract::kDrawMetaFlagGrounded;
    sprite.flags |= contract::kDrawMetaFlagScreenSupport;
    sprite.support_y = 0.65f;
    auto& pillar = plane({0.30f, 0.30f, 0.42f, 0.70f}, 0.8f, {0.35f, 0.35f, 0.40f, 1.0f}, kWhiteTexId, 4u);
    pillar.draw_id = kMeshBit | 2u;
    pillar.render_class = static_cast<u8>(contract::RenderClass::RaisedProp);
    pillar.flags |= contract::kDrawMetaFlagOccluder;
    return frame;
}

bool HasRGBChange(const DecodedImage& baseline, const DecodedImage& frame, UVec4 bounds) {
    for (u32 y = bounds.y; y < bounds.w; ++y) {
        for (u32 x = bounds.x; x < bounds.z; ++x) {
            const usize p = (static_cast<usize>(y) * kCaptureWidth + x) * 4u;
            if (!std::equal(frame.rgba8.data() + p, frame.rgba8.data() + p + 3u, baseline.rgba8.data() + p))
                return true;
        }
    }
    return false;
}

void CheckTailoredAuraTravel(Renderer& r, const fixtures::TemporaryDirectory& tmp, RenderFrameOutput& tailored,
                             const DecodedImage& base_no_cue) {
    auto& sample = tailored.auras.rows[0];
    tailored.auras.count = 1u;
    sample.instance = 1u;
    sample.owner = kAuraOwnerKey;
    sample.pose[0] = 1.0f;
    sample.limits[0] = 0.06f;
    sample.limits[1] = 0.20f;
    sample.limits[3] = 0.06f;
    sample.layer[0] = {{1.0f, 0.4f, 0.1f, 0.06f},   {6.0f, 0.0f, 0.5f, 6.0f}, {0.6f, 0.5f, 0.0f, 1.0f},
                       {7.5f, -32.0f, 7.5f, -4.0f}, {1.0f, 0.0f, 3.0f, 1.0f}, {}};
    tailored.vfx_cues.back().flags = 0u;
    const auto strip = CaptureFrame(r, tmp, "aura_strip.png", tailored);
    CHECK(HasRGBChange(base_no_cue, strip, {88u, 46u, 96u, 72u}));
    CHECK_FALSE(HasRGBChange(base_no_cue, strip, {75u, 48u, 85u, 70u}));
    CHECK_FALSE(HasRGBChange(base_no_cue, strip, {50u, 42u, 65u, 76u}));
    // With illumination held fixed, the split facet must open away from the right
    // flank and the paired ripple must sink towards the foot as travel increases.
    auto centroid = [&](f32 motif, f32 travel) {
        auto& layer = sample.layer[0];
        layer.motion[0] = motif;
        layer.motion[2] = travel;
        layer.band[2] = -0.24f;
        const auto frame = CaptureFrame(r, tmp, "aura_travel.png", tailored);
        Vec2 moment{};
        f32 sum = 0.0f;
        for (u32 y = 45u; y < 75u; ++y) {
            for (u32 x = 88u; x < 96u; ++x) {
                const f32 delta = static_cast<f32>(PixelRgbSum(frame, x, y) - PixelRgbSum(base_no_cue, x, y));
                moment += Vec2{static_cast<f32>(x), static_cast<f32>(y)} * delta;
                sum += delta;
            }
        }
        REQUIRE(sum > 0.0f);
        return moment / sum;
    };
    const auto clasp = centroid(2.0f, 0.1f);
    CHECK(centroid(2.0f, 0.9f).x > clasp.x + 1.0f);
    const auto pair = centroid(8.0f, 0.1f);
    const auto sunk = centroid(8.0f, 0.9f);
    CHECK(sunk.y > pair.y + 1.0f);
    CHECK(sunk.x < pair.x);
    sample.guard[0][0] = 5.0f;
    sample.guard[0][1] = -40.0f;
    sample.guard[0][2] = 24.0f;
    const auto guarded = CaptureFrame(r, tmp, "aura_guarded.png", tailored);
    CHECK(guarded.rgba8 == base_no_cue.rgba8);
}

TEST_CASE("renderer: tonemap_abi_to_glsl_mapping_and_organic_character_auras") {
    static_assert(ResolveEnvTonemapShaderOp(contract::kTonemapOriginal, Hd2dTonemapMode::None) == 0u);
    static_assert(ResolveEnvTonemapShaderOp(contract::kTonemapOriginal, Hd2dTonemapMode::Reinhard) == 1u);
    static_assert(ResolveEnvTonemapShaderOp(contract::kTonemapOriginal, Hd2dTonemapMode::Aces) == 2u);
    static_assert(ResolveEnvTonemapShaderOp(contract::kTonemapOriginal, Hd2dTonemapMode::Agx) == 3u);
    static_assert(ResolveEnvTonemapShaderOp(contract::kTonemapOriginal, Hd2dTonemapMode::Neutral) == 4u);
    static_assert(ResolveEnvTonemapShaderOp(contract::kTonemapPbrNeutral, Hd2dTonemapMode::None) == 4u);
    static_assert(ResolveEnvTonemapShaderOp(contract::kTonemapAgx, Hd2dTonemapMode::None) == 3u);
    static_assert(ResolveEnvTonemapShaderOp(contract::kTonemapAces, Hd2dTonemapMode::None) == 2u);
    static_assert(ResolveEnvTonemapShaderOp(99u, Hd2dTonemapMode::Agx) == 3u);
    CheckAuraPresentation();

    Renderer r;
    if (!r.Open(nullptr, nullptr, PresentationFilter::Nearest)) return;
    if (!rhi::HasHdrTargetSupport(r.Caps()) || r.Caps().is_software_rasterizer ||
        rhi::ClassifyFeatureTier(r.Caps()) == rhi::FeatureTier::Basic) {
        return;
    }

    const fixtures::TemporaryDirectory tmp;
    auto frame = MakeAuraScene();
    auto post = MakeHd2dPostPreset(Hd2dPresetId::ClassicCrisp);
    post.bloom.enabled = false;
    post.dof.enabled = false;
    post.cas.enabled = false;
    post.vignette.enabled = false;
    auto tone = post;
    tone.status_aura_fx = EffectIntensity::Off;
    tone.tonemap.mode = Hd2dTonemapMode::Neutral;
    const auto neutral_post = CaptureFrame(r, tmp, "tm_post_neutral.png", frame, tone);
    tone.tonemap.mode = Hd2dTonemapMode::Reinhard;
    const auto reinhard_post = CaptureFrame(r, tmp, "tm_post_reinhard.png", frame, tone);
    frame.environment.tonemap = contract::kTonemapPbrNeutral;
    const auto abi_neutral = CaptureFrame(r, tmp, "tm_abi_neutral.png", frame);
    CHECK(abi_neutral.rgba8 == neutral_post.rgba8);
    CHECK(abi_neutral.rgba8 != reinhard_post.rgba8);

    post.modern_lighting = true;
    post.status_aura_fx = EffectIntensity::Balanced;
    const auto base_no_cue = CaptureFrame(r, tmp, "aura_base_no_cue.png", frame, post);
    frame.vfx_cues.push_back(sim::VfxCue{
        .kind = aura::kVfxCueKindStatusAura,
        .motif_id = kAuraOwnerKey,
        .x = 0.50f,
        .y = 0.65f,
        .z = 1200.0f,
        .target_x = 0.8f,
        .target_y = 32.0f,
        .target_z = 0.0f,
        .intensity = 1.0f,
        .scale = 1.0f,
        .flags = aura::PackAuraCueFlags(0xFFE664u, 1u, false),
    });
    post.status_aura_fx = EffectIntensity::Off;
    const auto disabled = CaptureFrame(r, tmp, "aura_disabled_with_cue.png", frame, post);
    CHECK(disabled.rgba8 == base_no_cue.rgba8);

    // Only the right flank lights up. The core, pillar and distant backdrop must match exactly.
    post.status_aura_fx = EffectIntensity::Balanced;
    const auto active = CaptureFrame(r, tmp, "aura_active.png", frame, post);
    CHECK(HasRGBChange(base_no_cue, active, {89u, 46u, 96u, 72u}));
    CHECK_FALSE(HasRGBChange(base_no_cue, active, {75u, 48u, 85u, 70u}));
    CHECK_FALSE(HasRGBChange(base_no_cue, active, {50u, 42u, 65u, 76u}));
    CHECK_FALSE(HasRGBChange(base_no_cue, active, {115u, 10u, 155u, 110u}));
    CheckTailoredAuraTravel(r, tmp, frame, base_no_cue);
}

TEST_CASE("lighting: transient spell light pulses survive frame-light clears and drive reactive shadows") {
    VisualFxSystem fx{};
    WeatherParticlePool pool{};
    fx.SetViewportSize(320.0f, 240.0f);

    // 1. Frame-owned local lights clear independently without erasing fresh transient spell light pulses.
    REQUIRE(fx.SubmitLocalLight({.position = {80.0f, 120.0f, 0.0f},
                                 .radius = 64.0f,
                                 .linear_color = {1.0f, 0.85f, 0.60f},
                                 .intensity = 1.0f,
                                 .source_id = 1u,
                                 .priority = LightPriorityTier::SecondaryAccent,
                                 .casts_shadow = true,
                                 .frame_owned = true,
                                 .active = true}));
    VisualMotifDesc kyrie = MakeCombatMotif(
        CombatMotifId::HolyRadiance,
        CombatMotifParams{.anchor = fx.MapScreen(240.0f, 120.0f), .origin = fx.MapScreen(80.0f, 120.0f), .level = 3});
    kyrie.anchor.view_z = 8.0f;
    const VisualDispatchResult res = fx.Dispatch(kyrie, pool);
    CHECK(res.impulse_id != 0u);
    CHECK(res.emitted_particles > 0u);
    CHECK((fx.HasTimedLocalLights() && fx.ActiveLocalLightCount() == 2u));

    fx.ClearFrameLocalLights();
    CHECK(fx.ActiveLocalLightCount() == 1u);
    CHECK(fx.HasTimedLocalLights());

    // 2. Active shadow-casting spell light steers SolveCharacterShadow away from the spell position,
    //    while non-shadow-casting cosmetic SecondaryAccent lights do not.
    SceneEnvironment env{};
    env.hd_lighting = true;
    env.interior = true;
    env.sun_color = {1.0f, 1.0f, 1.0f, 0.10f};
    auto post = MakeHd2dPostPreset(Hd2dPresetId::Hd2dBalanced);
    post.reduced_motion = true;

    const auto spell_lit = BuildWorldLightingState(env, post, fx, pool, {320u, 240u}, 0.0f);
    REQUIRE(spell_lit.local_light_count >= 1u);
    CHECK(spell_lit.local_lights[0].casts_shadow);
    // Actor at x=160, spell light at x=240 (right of actor) -> shadow must cast left (cast_dir_2d.x < 0).
    const auto reactive = SolveCharacterShadow({160.0f, 120.0f}, 12.0f, 28.0f, spell_lit);
    CHECK(reactive.cast_dir_2d.x < 0.0f);
    CHECK(reactive.cast_opacity > 0.0f);

    // Panning moves a fading pulse on screen while preserving its world anchor and hue.
    const auto camera = BuildWorldCameraBasis(MakeCam(), {320u, 240u});
    const auto moved = BuildWorldCameraBasis(MakeCam(10, 0.1f, 100, {1, 0, 0}), {320u, 240u});
    WeatherParticlePool empty{};
    post.reduced_motion = false;
    fx.AnchorTimedLights(camera);
    const auto at_birth = BuildWorldLightingState(env, post, fx, empty, {320u, 240u}, 0, &camera);
    REQUIRE(at_birth.local_light_count == 1u);
    const auto& pulse = at_birth.local_lights[0];
    CHECK(pulse.screen_pos.x == doctest::Approx(0.75f));
    CHECK(pulse.world_pos_rad.z == doctest::Approx(2.0f));
    fx.Step(0.01f);
    fx.AnchorTimedLights(moved);
    const auto after_pan = BuildWorldLightingState(env, post, fx, empty, {320u, 240u}, 0.01f, &moved);
    REQUIRE(after_pan.local_light_count == 1u);
    const auto& fading = after_pan.local_lights[0];
    CHECK(fading.screen_pos.x < pulse.screen_pos.x);
    CHECK((fading.world_pos_rad == pulse.world_pos_rad && fading.linear_color == pulse.linear_color));
    CHECK(fading.intensity < pulse.intensity);

    // 3. Stepping past the pulse duration expires the transient spell light cleanly.
    fx.Step(2.0f);
    CHECK_FALSE(fx.HasTimedLocalLights());
    CHECK(fx.ActiveLocalLightCount() == 0u);
}

} // namespace
