#include <engine/client/vsm.hpp>

#include <doctest/doctest.h>

namespace {

using namespace client;

TEST_CASE("vsm: FeatureTier gating enables VSM only on High and Ultra") {
    CHECK_FALSE(IsVsmSupported(rhi::FeatureTier::Basic));
    CHECK_FALSE(IsVsmSupported(rhi::FeatureTier::Standard));
    CHECK(IsVsmSupported(rhi::FeatureTier::High));
    CHECK(IsVsmSupported(rhi::FeatureTier::Ultra));

    const VsmConfig basic_cfg = MakeVsmConfigForTier(rhi::FeatureTier::Basic);
    CHECK_FALSE(basic_cfg.enabled);
    CHECK(basic_cfg.max_physical_pages == 0u);

    const VsmConfig std_cfg = MakeVsmConfigForTier(rhi::FeatureTier::Standard);
    CHECK_FALSE(std_cfg.enabled);

    const VsmConfig high_cfg = MakeVsmConfigForTier(rhi::FeatureTier::High);
    CHECK(high_cfg.enabled);
    CHECK(high_cfg.pages_per_axis == 128u);
    CHECK(high_cfg.page_size_texels == 128u);
    CHECK(high_cfg.pages_per_axis * high_cfg.page_size_texels == kVsmVirtualResolution);

    const VsmConfig ultra_cfg = MakeVsmConfigForTier(rhi::FeatureTier::Ultra);
    CHECK(ultra_cfg.enabled);
    CHECK(ultra_cfg.max_physical_pages > high_cfg.max_physical_pages);
    CHECK(ultra_cfg.clipmap_levels > high_cfg.clipmap_levels);

    VirtualShadowMap disabled_vsm;
    disabled_vsm.Initialize(basic_cfg);
    CHECK_FALSE(disabled_vsm.Enabled());
    CHECK_FALSE(disabled_vsm.MarkPageVisible(VsmPageKey{0u, 0u, 0u}).has_value());
    CHECK_FALSE(disabled_vsm.Lookup(VsmPageKey{0u, 0u, 0u}).has_value());
}

TEST_CASE("vsm: demand allocation, static cache hits, and packed GPU page table lookup") {
    VirtualShadowMap vsm;
    vsm.Initialize(VsmConfig{
        .enabled = true,
        .clipmap_levels = 2u,
        .pages_per_axis = 16u,
        .page_size_texels = 128u,
        .max_physical_pages = 8u,
        .atlas_pages_per_axis = 4u,
        .base_half_extent = 16.0f,
    });

    const VsmPageKey key{0u, 3u, 5u};
    vsm.BeginFrame(2u);
    const auto alloc = vsm.MarkPageVisible(key, false);
    REQUIRE(alloc.has_value());
    CHECK(alloc->physical_slot != kVsmInvalidSlot);
    CHECK_FALSE(alloc->static_valid);
    CHECK(vsm.Stats().cache_misses == 1u);
    CHECK(vsm.Stats().static_renders == 1u);
    CHECK(vsm.Stats().cache_hits == 0u);

    const u32 packed = vsm.PackPageTableEntry(key);
    CHECK((packed & kVsmPackedResidentBit) != 0u);
    CHECK((packed & kVsmPackedDynamicDirtyBit) == 0u);
    CHECK(((packed >> kVsmPackedPageXShift) & kVsmPackedPageMask) == alloc->physical_page.x);
    CHECK(((packed >> kVsmPackedPageYShift) & kVsmPackedPageMask) == alloc->physical_page.y);

    vsm.MarkPageRendered(key, true, true);

    vsm.BeginFrame(3u);
    const auto hit = vsm.MarkPageVisible(key, false);
    REQUIRE(hit.has_value());
    CHECK(hit->physical_slot == alloc->physical_slot);
    CHECK(hit->static_valid);
    CHECK_FALSE(hit->dynamic_dirty);
    CHECK(vsm.Stats().cache_hits == 1u);
    CHECK(vsm.Stats().cache_misses == 0u);
    CHECK(vsm.Stats().static_renders == 0u);
}

TEST_CASE("vsm: static invalidation re-renders while dynamic invalidation preserves static cache") {
    VirtualShadowMap vsm;
    vsm.Initialize(VsmConfig{
        .enabled = true,
        .clipmap_levels = 2u,
        .pages_per_axis = 16u,
        .page_size_texels = 128u,
        .max_physical_pages = 8u,
        .atlas_pages_per_axis = 4u,
        .base_half_extent = 16.0f,
    });

    const VsmPageKey k_a{0u, 2u, 2u};
    const VsmPageKey k_b{0u, 10u, 10u};
    vsm.BeginFrame(2u);
    REQUIRE(vsm.MarkPageVisible(k_a).has_value());
    REQUIRE(vsm.MarkPageVisible(k_b).has_value());
    vsm.MarkPageRendered(k_a, true, true);
    vsm.MarkPageRendered(k_b, true, true);

    const u32 dyn_dirty = vsm.InvalidateDynamicRect(0u, VsmPageRect{2u, 2u, 3u, 3u});
    CHECK(dyn_dirty == 1u);
    const auto look_a = vsm.Lookup(k_a);
    REQUIRE(look_a.has_value());
    CHECK(look_a->static_valid);
    CHECK(look_a->dynamic_dirty);
    CHECK((vsm.PackPageTableEntry(k_a) & kVsmPackedDynamicDirtyBit) != 0u);

    vsm.BeginFrame(3u);
    const auto re_a = vsm.MarkPageVisible(k_a);
    REQUIRE(re_a.has_value());
    CHECK(vsm.Stats().cache_hits == 1u);
    CHECK(vsm.Stats().static_renders == 0u);
    CHECK(vsm.Stats().dynamic_renders == 1u);

    const u32 stat_inv = vsm.InvalidateStaticRect(0u, VsmPageRect{10u, 10u, 11u, 11u});
    CHECK(stat_inv == 1u);
    const auto look_b = vsm.Lookup(k_b);
    REQUIRE(look_b.has_value());
    CHECK_FALSE(look_b->static_valid);
    CHECK(look_b->dynamic_dirty);

    const auto re_b = vsm.MarkPageVisible(k_b);
    REQUIRE(re_b.has_value());
    CHECK(vsm.Stats().static_renders == 1u);
}

TEST_CASE("vsm: LRU eviction replaces oldest non-visible page and guards current-frame exhaustion") {
    VirtualShadowMap vsm;
    vsm.Initialize(VsmConfig{
        .enabled = true,
        .clipmap_levels = 1u,
        .pages_per_axis = 8u,
        .page_size_texels = 128u,
        .max_physical_pages = 3u,
        .atlas_pages_per_axis = 2u,
        .base_half_extent = 16.0f,
    });

    const VsmPageKey p0{0u, 0u, 0u};
    const VsmPageKey p1{0u, 1u, 0u};
    const VsmPageKey p2{0u, 2u, 0u};
    const VsmPageKey p3{0u, 3u, 0u};

    vsm.BeginFrame(2u);
    REQUIRE(vsm.MarkPageVisible(p0).has_value());
    REQUIRE(vsm.MarkPageVisible(p1).has_value());
    REQUIRE(vsm.MarkPageVisible(p2).has_value());
    CHECK(vsm.ResidentPageCount() == 3u);

    // Exhausting pool within the same frame fails safely without evicting visible pages.
    CHECK_FALSE(vsm.MarkPageVisible(p3).has_value());
    CHECK(vsm.Stats().pool_exhausted == 1u);

    // Touch p0 on frame 3 so p1 becomes the least recently used page.
    vsm.BeginFrame(3u);
    REQUIRE(vsm.MarkPageVisible(p0).has_value());
    const auto p3_alloc = vsm.MarkPageVisible(p3);
    REQUIRE(p3_alloc.has_value());
    CHECK(vsm.Stats().evictions == 1u);
    CHECK(vsm.Lookup(p0).has_value());
    CHECK_FALSE(vsm.Lookup(p1).has_value());
    CHECK(vsm.Lookup(p2).has_value());
    CHECK(vsm.Lookup(p3).has_value());
}

TEST_CASE("vsm: world rect marking, clipmap lookup, and center scrolling invalidation") {
    VirtualShadowMap vsm;
    vsm.Initialize(VsmConfig{
        .enabled = true,
        .clipmap_levels = 3u,
        .pages_per_axis = 16u,
        .page_size_texels = 128u,
        .max_physical_pages = 64u,
        .atlas_pages_per_axis = 8u,
        .base_half_extent = 16.0f,
    });

    vsm.BeginFrame(2u);
    const u32 marked = vsm.MarkWorldRectVisible(Vec2{-2.0f, -2.0f}, Vec2{2.0f, 2.0f});
    CHECK(marked >= 4u);
    const auto world_hit = vsm.LookupWorldPosition(Vec3{0.5f, 0.0f, 0.5f});
    REQUIRE(world_hit.has_value());

    const auto key = vsm.WorldToPageKey(0u, Vec2{0.5f, 0.5f});
    REQUIRE(key.has_value());
    vsm.MarkPageRendered(*key, true, true);
    CHECK(vsm.Lookup(*key)->static_valid);

    // World invalidation with static_casters_moved=false keeps static_valid intact.
    (void)vsm.InvalidateWorldRect(Vec2{0.0f, 0.0f}, Vec2{1.0f, 1.0f}, false);
    CHECK(vsm.Lookup(*key)->static_valid);
    CHECK(vsm.Lookup(*key)->dynamic_dirty);

    // Large clipmap scroll invalidates cached border pages.
    vsm.UpdateClipmapCenter(Vec3{64.0f, 0.0f, 64.0f});
    CHECK_FALSE(vsm.Lookup(*key)->static_valid);
}

} // namespace
