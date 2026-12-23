#pragma once

// Virtual Shadow Maps (VSM): 16384x16384 virtual clipmap page tables backed by a
// bounded physical page pool with demand-driven marking, static caching, dirty-rect
// invalidation, intrusive O(1) LRU eviction, and FeatureTier gating.

#include <engine/base/math.hpp>
#include <engine/base/scalars.hpp>
#include <engine/base/types.hpp>
#include <engine/rhi/types.hpp>

#include <vector>

namespace client {

using core::f32;
using core::i32;
using core::Opt;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::UVec2;
using core::Vec2;
using core::Vec3;

inline constexpr u32 kVsmVirtualResolution = 16384u;
inline constexpr u32 kVsmPageSize = 128u;
inline constexpr u32 kVsmPagesPerAxis = kVsmVirtualResolution / kVsmPageSize;
inline constexpr u32 kVsmDefaultClipmapLevels = 4u;
inline constexpr u32 kVsmUltraClipmapLevels = 6u;
inline constexpr u32 kVsmMaxClipmapLevels = 8u;
inline constexpr u32 kVsmDefaultPhysicalPages = 256u;
inline constexpr u32 kVsmUltraPhysicalPages = 1024u;
inline constexpr u32 kVsmPhysicalAtlasPagesPerAxis = 16u;
inline constexpr u32 kVsmUltraAtlasPagesPerAxis = 32u;
inline constexpr f32 kVsmDefaultBaseHalfExtent = 16.0f;
inline constexpr u32 kVsmInvalidSlot = ~0u;

// GPU page table bit layout shared with shaders/post/vsm_resolve.frag.
inline constexpr u32 kVsmPackedResidentBit = 1u << 31u;
inline constexpr u32 kVsmPackedDynamicDirtyBit = 1u << 30u;
inline constexpr u32 kVsmPackedPageXShift = 0u;
inline constexpr u32 kVsmPackedPageYShift = 12u;
inline constexpr u32 kVsmPackedPageMask = 0x0FFFu;

struct VsmConfig {
    bool enabled = true;
    u32 clipmap_levels = kVsmDefaultClipmapLevels;
    u32 pages_per_axis = kVsmPagesPerAxis;
    u32 page_size_texels = kVsmPageSize;
    u32 max_physical_pages = kVsmDefaultPhysicalPages;
    u32 atlas_pages_per_axis = kVsmPhysicalAtlasPagesPerAxis;
    f32 base_half_extent = kVsmDefaultBaseHalfExtent;
};

struct VsmPageKey {
    u32 level = 0u;
    u32 page_x = 0u;
    u32 page_y = 0u;

    constexpr auto operator<=>(const VsmPageKey&) const noexcept = default;
};

struct VsmPageRect {
    u32 min_x = 0u;
    u32 min_y = 0u;
    u32 max_x = 0u;
    u32 max_y = 0u;
};

struct VsmPageLookup {
    u32 physical_slot = kVsmInvalidSlot;
    UVec2 physical_page{0u, 0u};
    Vec2 atlas_uv_min{0.0f, 0.0f};
    Vec2 atlas_uv_max{0.0f, 0.0f};
    bool static_valid = false;
    bool dynamic_dirty = false;
};

struct VsmFrameStats {
    u32 pages_marked = 0u;
    u32 cache_hits = 0u;
    u32 cache_misses = 0u;
    u32 static_renders = 0u;
    u32 dynamic_renders = 0u;
    u32 evictions = 0u;
    u32 pool_exhausted = 0u;
    u32 resident_pages = 0u;
    u32 free_pages = 0u;
};

// VSM requires High or Ultra hardware tier.
[[nodiscard]] constexpr bool IsVsmSupported(rhi::FeatureTier tier) noexcept {
    return tier == rhi::FeatureTier::High || tier == rhi::FeatureTier::Ultra;
}

// Builds a sanitized VSM configuration gated by the given device FeatureTier.
[[nodiscard]] VsmConfig MakeVsmConfigForTier(rhi::FeatureTier tier) noexcept;

// Packs a physical page lookup into the 32-bit GPU page table format.
[[nodiscard]] constexpr u32 PackVsmPageTableEntry(const VsmPageLookup& lookup) noexcept {
    if (lookup.physical_slot == kVsmInvalidSlot) return 0u;
    u32 packed = kVsmPackedResidentBit;
    if (lookup.dynamic_dirty) packed |= kVsmPackedDynamicDirtyBit;
    packed |= ((lookup.physical_page.x & kVsmPackedPageMask) << kVsmPackedPageXShift);
    packed |= ((lookup.physical_page.y & kVsmPackedPageMask) << kVsmPackedPageYShift);
    return packed;
}

class VirtualShadowMap {
public:
    VirtualShadowMap() = default;

    // Allocates flat page table and bounded physical page pool up front.
    void Initialize(const VsmConfig& config);

    // Advances the frame counter and clears per-frame visibility marks without heap allocation.
    void BeginFrame(u64 frame_index) noexcept;

    // Updates clipmap world center and invalidates scrolled border pages.
    void UpdateClipmapCenter(Vec3 world_center) noexcept;

    // Marks a virtual page visible and allocates/hits its physical page in O(1).
    [[nodiscard]] Opt<VsmPageLookup> MarkPageVisible(VsmPageKey key, bool has_dynamic_casters = false) noexcept;

    // Marks all virtual pages overlapping a world-space XZ footprint at the finest covering level.
    u32 MarkWorldRectVisible(Vec2 world_min_xz, Vec2 world_max_xz, bool has_dynamic_casters = false) noexcept;

    // Marks a static page range [min, max) invalid so cached shadow data is re-rendered on demand.
    u32 InvalidateStaticRect(u32 level, VsmPageRect rect) noexcept;

    // Marks a dynamic page range [min, max) dirty without discarding cached static geometry.
    u32 InvalidateDynamicRect(u32 level, VsmPageRect rect) noexcept;

    // Invalidates cached pages overlapping a world-space XZ rectangle across all clipmap levels.
    u32 InvalidateWorldRect(Vec2 min_xz, Vec2 max_xz, bool static_moved) noexcept;

    // Marks a resident page rendered after static/dynamic shadow rasterization completes.
    void MarkPageRendered(VsmPageKey key, bool rendered_static, bool rendered_dynamic) noexcept;

    [[nodiscard]] Opt<VsmPageLookup> Lookup(VsmPageKey key) const noexcept;
    [[nodiscard]] Opt<VsmPageLookup> LookupWorldPosition(Vec3 world_pos) const noexcept;
    [[nodiscard]] u32 PackPageTableEntry(VsmPageKey key) const noexcept;
    [[nodiscard]] Opt<VsmPageKey> WorldToPageKey(u32 level, Vec2 world_xz) const noexcept;
    [[nodiscard]] f32 LevelHalfExtent(u32 level) const noexcept;

    [[nodiscard]] const VsmConfig& Config() const noexcept { return m_config; }
    [[nodiscard]] const VsmFrameStats& Stats() const noexcept { return m_stats; }
    [[nodiscard]] bool Enabled() const noexcept { return m_config.enabled && m_config.max_physical_pages > 0u; }
    [[nodiscard]] u64 CurrentFrame() const noexcept { return m_frame_index; }
    [[nodiscard]] u32 ResidentPageCount() const noexcept { return m_resident_count; }

private:
    struct PhysicalSlot {
        u32 flat_page_index = kVsmInvalidSlot;
        u64 last_used_frame = 0u;
        u64 visible_frame = 0u;
        u32 lru_prev = kVsmInvalidSlot;
        u32 lru_next = kVsmInvalidSlot;
        bool resident = false;
        bool static_valid = false;
        bool dynamic_dirty = false;
    };

    [[nodiscard]] bool IsValidKey(VsmPageKey key) const noexcept;
    [[nodiscard]] usize FlatPageIndex(VsmPageKey key) const noexcept;
    [[nodiscard]] VsmPageLookup MakeLookupForSlot(u32 slot_idx) const noexcept;
    [[nodiscard]] u32 AllocateOrEvictSlot() noexcept;
    void LruRemove(u32 slot_idx) noexcept;
    void LruPushFront(u32 slot_idx) noexcept;
    void LruTouch(u32 slot_idx) noexcept;
    void ReleaseSlotMapping(u32 slot_idx) noexcept;

    VsmConfig m_config{};
    VsmFrameStats m_stats{};
    std::vector<u32> m_page_to_slot;
    std::vector<PhysicalSlot> m_pool;
    std::vector<u32> m_free_slots;
    std::vector<IVec2> m_level_origins;
    u32 m_lru_head = kVsmInvalidSlot;
    u32 m_lru_tail = kVsmInvalidSlot;
    u32 m_resident_count = 0u;
    u64 m_frame_index = 1u;
};

} // namespace client
