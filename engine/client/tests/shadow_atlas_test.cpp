#include <engine/client/shadow_atlas.hpp>

#include <cmath>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace client;

[[nodiscard]] rhi::DeviceCapabilities MakeCaps(bool hdr, bool compute, bool depth_mrt, bool msaa4x, u32 samplers,
                                               bool constrained) {
    return rhi::DeviceCapabilities{
        .max_fragment_samplers = samplers,
        .supports_hdr_float = hdr,
        .supports_compute = compute,
        .supports_depth_mrt = depth_mrt,
        .supports_msaa_4x = msaa4x,
        .is_constrained_backend = constrained,
    };
}

[[nodiscard]] bool TilesOverlap(const ShadowTile& a, const ShadowTile& b) noexcept {
    const bool sep_x = (a.x + a.size <= b.x) || (b.x + b.size <= a.x);
    const bool sep_y = (a.y + a.size <= b.y) || (b.y + b.size <= a.y);
    return !(sep_x || sep_y);
}

} // namespace

TEST_CASE("shadow_atlas gates resolution, tile budget, and PCF mode by LightingQuality and FeatureTier") {
    const auto basic = MakeCaps(false, false, false, false, 8u, true);
    const auto standard = MakeCaps(true, false, false, false, 8u, false);
    const auto high = MakeCaps(true, true, true, false, 8u, false);
    const auto ultra = MakeCaps(true, true, true, true, 16u, false);

    CHECK_FALSE(ResolveShadowAtlasConfig(LightingQuality::High, basic).enabled);
    CHECK_FALSE(ResolveShadowAtlasConfig(LightingQuality::Off, ultra).enabled);

    const ShadowAtlasConfig std_high = ResolveShadowAtlasConfig(LightingQuality::High, standard);
    CHECK(std_high.enabled);
    CHECK(std_high.atlas_size_px == 1024u);
    CHECK(std_high.sun_tile_size_px == 512u);
    CHECK(std_high.pcf_mode == ShadowPcfMode::Poisson8);

    const ShadowAtlasConfig high_cfg = ResolveShadowAtlasConfig(LightingQuality::High, high);
    CHECK(high_cfg.enabled);
    CHECK(high_cfg.atlas_size_px == 2048u);
    CHECK(high_cfg.sun_tile_size_px == 1024u);
    CHECK(high_cfg.max_point_lights == 8u);

    const ShadowAtlasConfig ultra_cfg = ResolveShadowAtlasConfig(LightingQuality::Ultra, ultra);
    CHECK(ultra_cfg.enabled);
    CHECK(ultra_cfg.atlas_size_px == 2048u);
    CHECK(ultra_cfg.pcf_mode == ShadowPcfMode::Poisson16);
}

TEST_CASE("shadow_atlas allocates deterministic non-overlapping tiles and handles overflow") {
    const auto high = MakeCaps(true, true, true, false, 8u, false);
    ShadowAtlasConfig cfg = ResolveShadowAtlasConfig(LightingQuality::Medium, high);
    cfg.atlas_size_px = 1024u;
    cfg.sun_tile_size_px = 512u;
    cfg.point_tile_size_px = 256u;
    cfg.max_point_lights = 4u;

    ShadowAtlas atlas;
    atlas.Reset(cfg);

    const DirectionalLight sun =
        MakeDirectionalLightFromAngles(45.0f, 30.0f, Vec3{1.0f, 0.95f, 0.85f}, 3.0f, 0.53f, 2u);
    CHECK(sun.direction.y > 0.5f);
    CHECK(sun.angular_radius_deg == doctest::Approx(0.53f));
    CHECK(sun.cascade_count == 2u);

    std::vector<ShadowTile> cascades;
    const u32 got_cascades = atlas.AllocateDirectionalCascades(1u, sun, Vec3{0.0f}, 100.0f, cascades);
    REQUIRE(got_cascades == 2u);
    REQUIRE(cascades.size() == 2u);
    CHECK(cascades[0].is_directional);
    CHECK(cascades[1].is_directional);
    CHECK_FALSE(TilesOverlap(cascades[0], cascades[1]));

    for (u32 i = 0u; i < 4u; ++i) {
        const auto pt = atlas.AllocatePointLight(100u + i, Vec3{static_cast<f32>(i), 2.0f, 0.0f}, 12.0f, i % 6u);
        REQUIRE(pt.has_value());
        CHECK_FALSE(pt->is_directional);
    }
    CHECK_FALSE(atlas.Overflowed());
    CHECK(atlas.AllocatedPointCount() == 4u);

    // 5th point light exceeds budget and reports overflow cleanly without corrupting existing tiles.
    CHECK_FALSE(atlas.AllocatePointLight(200u, Vec3{0.0f}, 10.0f, 0u).has_value());
    CHECK(atlas.Overflowed());
    CHECK(atlas.OverflowCount() == 1u);

    const Span<const ShadowTile> all = atlas.Tiles();
    for (usize i = 0u; i < all.size(); ++i) {
        CHECK(all[i].x + all[i].size <= cfg.atlas_size_px);
        CHECK(all[i].y + all[i].size <= cfg.atlas_size_px);
        CHECK(all[i].uv_rect.z > 0.0f);
        CHECK(all[i].uv_rect.w > 0.0f);
        for (usize j = i + 1u; j < all.size(); ++j) {
            CHECK_FALSE(TilesOverlap(all[i], all[j]));
        }
    }
}

TEST_CASE("shadow_atlas texel snapping stabilizes light-space matrix across sub-texel shifts") {
    const Vec3 dir{0.35f, 0.85f, 0.39f};
    constexpr f32 kHalfExtent = 32.0f;
    constexpr f32 kDepthRange = 128.0f;
    constexpr u32 kTileSize = 512u;
    const f32 texel_world = (2.0f * kHalfExtent) / static_cast<f32>(kTileSize);

    const Mat4 vp_a = BuildTexelSnappedOrthoViewProj(dir, Vec3{0.0f, 0.0f, 0.0f}, kHalfExtent, kDepthRange, kTileSize);
    const Mat4 vp_b =
        BuildTexelSnappedOrthoViewProj(dir, Vec3{texel_world * 0.1f, 0.0f, 0.0f}, kHalfExtent, kDepthRange, kTileSize);
    const Mat4 vp_c =
        BuildTexelSnappedOrthoViewProj(dir, Vec3{texel_world * 4.0f, 0.0f, 0.0f}, kHalfExtent, kDepthRange, kTileSize);

    // Sub-texel shift snaps to the same light-space texel grid origin.
    f32 diff_sub = 0.0f;
    f32 diff_multi = 0.0f;
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            diff_sub += std::abs(vp_a[col][row] - vp_b[col][row]);
            diff_multi += std::abs(vp_a[col][row] - vp_c[col][row]);
        }
    }
    CHECK(diff_sub < 0.01f);
    CHECK(diff_multi > diff_sub);

    const Mat4 point_vp = BuildPointFaceViewProj(Vec3{1.0f, 2.0f, 3.0f}, 15.0f, 0u);
    CHECK(std::isfinite(point_vp[0][0]));
    CHECK(std::isfinite(point_vp[3][3]));
}
