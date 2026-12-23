#include <engine/client/vsm.hpp>

#include <algorithm>
#include <cmath>

namespace client {
namespace {

constexpr u32 kMinPageSize = 16u;
constexpr f32 kLevelExtentScale = 2.0f;

[[nodiscard]] VsmConfig SanitizeConfig(VsmConfig cfg) noexcept {
    if (!cfg.enabled || cfg.max_physical_pages == 0u) return {.enabled = false, .max_physical_pages = 0u};
    cfg.clipmap_levels = std::clamp(cfg.clipmap_levels, 1u, kVsmMaxClipmapLevels);
    cfg.pages_per_axis = std::max(cfg.pages_per_axis, 1u);
    cfg.page_size_texels = std::max(cfg.page_size_texels, kMinPageSize);
    if (!std::isfinite(cfg.base_half_extent) || cfg.base_half_extent < 1.0f)
        cfg.base_half_extent = kVsmDefaultBaseHalfExtent;
    if (cfg.atlas_pages_per_axis == 0u)
        cfg.atlas_pages_per_axis =
            std::max(static_cast<u32>(std::ceil(std::sqrt(static_cast<f32>(cfg.max_physical_pages)))), 1u);
    cfg.max_physical_pages = std::min(cfg.max_physical_pages, cfg.atlas_pages_per_axis * cfg.atlas_pages_per_axis);
    return cfg;
}
[[nodiscard]] VsmPageRect ClampRect(VsmPageRect r, u32 axis) noexcept {
    r.min_x = std::min(r.min_x, axis);
    r.min_y = std::min(r.min_y, axis);
    r.max_x = std::clamp(r.max_x, r.min_x, axis);
    r.max_y = std::clamp(r.max_y, r.min_y, axis);
    return r;
}

[[nodiscard]] u32 InvalidateRectPages(u32 axis, u32 levels, const std::vector<u32>& page_to_slot, u32 level,
                                      VsmPageRect rect, bool clear_static, auto& pool) noexcept {
    if (level >= levels) return 0u;
    const VsmPageRect c = ClampRect(rect, axis);
    u32 count = 0u;
    for (u32 py = c.min_y; py < c.max_y; ++py) {
        const usize row = (static_cast<usize>(level) * axis + py) * axis;
        for (u32 px = c.min_x; px < c.max_x; ++px) {
            const u32 slot_idx = page_to_slot[row + px];
            if (slot_idx == kVsmInvalidSlot) continue;
            if (clear_static) pool[slot_idx].static_valid = false;
            pool[slot_idx].dynamic_dirty = true;
            ++count;
        }
    }
    return count;
}

} // namespace

VsmConfig MakeVsmConfigForTier(rhi::FeatureTier tier) noexcept {
    if (!IsVsmSupported(tier)) return VsmConfig{.enabled = false, .max_physical_pages = 0u};
    const bool ultra = (tier == rhi::FeatureTier::Ultra);
    return VsmConfig{
        .enabled = true,
        .clipmap_levels = ultra ? kVsmUltraClipmapLevels : kVsmDefaultClipmapLevels,
        .pages_per_axis = kVsmPagesPerAxis,
        .page_size_texels = kVsmPageSize,
        .max_physical_pages = ultra ? kVsmUltraPhysicalPages : kVsmDefaultPhysicalPages,
        .atlas_pages_per_axis = ultra ? kVsmUltraAtlasPagesPerAxis : kVsmPhysicalAtlasPagesPerAxis,
        .base_half_extent = kVsmDefaultBaseHalfExtent,
    };
}

void VirtualShadowMap::Initialize(const VsmConfig& config) {
    m_config = SanitizeConfig(config);
    m_stats = {};
    m_lru_head = m_lru_tail = kVsmInvalidSlot;
    m_resident_count = 0u;
    m_frame_index = 1u;
    m_page_to_slot.clear();
    m_pool.clear();
    m_free_slots.clear();
    m_level_origins.clear();
    if (!m_config.enabled) return;
    const usize lvl_pages = static_cast<usize>(m_config.pages_per_axis) * m_config.pages_per_axis;
    m_page_to_slot.assign(lvl_pages * m_config.clipmap_levels, kVsmInvalidSlot);
    m_pool.resize(m_config.max_physical_pages);
    m_level_origins.assign(m_config.clipmap_levels, IVec2{0, 0});
    m_free_slots.reserve(m_config.max_physical_pages);
    for (u32 i = m_config.max_physical_pages; i > 0u; --i) m_free_slots.push_back(i - 1u);
    m_stats.free_pages = m_config.max_physical_pages;
}
void VirtualShadowMap::BeginFrame(u64 frame_index) noexcept {
    m_frame_index = std::max<u64>(frame_index, m_frame_index + 1u);
    m_stats = {.resident_pages = m_resident_count, .free_pages = static_cast<u32>(m_free_slots.size())};
}

void VirtualShadowMap::UpdateClipmapCenter(Vec3 world_center) noexcept {
    if (!Enabled() || !std::isfinite(world_center.x) || !std::isfinite(world_center.z)) return;
    const u32 axis = m_config.pages_per_axis;
    const auto axis_i = static_cast<i32>(axis);
    for (u32 lvl = 0u; lvl < m_config.clipmap_levels; ++lvl) {
        const f32 page_w = (LevelHalfExtent(lvl) * kLevelExtentScale) / static_cast<f32>(axis);
        const IVec2 next{static_cast<i32>(std::floor(world_center.x / page_w)),
                         static_cast<i32>(std::floor(world_center.z / page_w))};
        const IVec2 d = next - m_level_origins[lvl];
        m_level_origins[lvl] = next;
        if (d.x == 0 && d.y == 0) continue;
        if (std::abs(d.x) >= axis_i || std::abs(d.y) >= axis_i) {
            (void)InvalidateStaticRect(lvl, {0u, 0u, axis, axis});
        } else {
            if (d.x != 0)
                (void)InvalidateStaticRect(lvl, d.x > 0 ? VsmPageRect{axis - static_cast<u32>(d.x), 0u, axis, axis}
                                                        : VsmPageRect{0u, 0u, static_cast<u32>(-d.x), axis});
            if (d.y != 0)
                (void)InvalidateStaticRect(lvl, d.y > 0 ? VsmPageRect{0u, axis - static_cast<u32>(d.y), axis, axis}
                                                        : VsmPageRect{0u, 0u, axis, static_cast<u32>(-d.y)});
        }
    }
}

Opt<VsmPageLookup> VirtualShadowMap::MarkPageVisible(VsmPageKey key, bool has_dynamic_casters) noexcept {
    if (!Enabled() || !IsValidKey(key)) return std::nullopt;
    const usize flat_idx = FlatPageIndex(key);
    u32 slot_idx = m_page_to_slot[flat_idx];
    ++m_stats.pages_marked;
    if (slot_idx != kVsmInvalidSlot) {
        PhysicalSlot& s = m_pool[slot_idx];
        s.visible_frame = s.last_used_frame = m_frame_index;
        LruTouch(slot_idx);
        if (has_dynamic_casters) s.dynamic_dirty = true;
        if (s.static_valid) {
            ++m_stats.cache_hits;
        } else {
            ++m_stats.cache_misses;
            ++m_stats.static_renders;
        }
        if (s.dynamic_dirty) ++m_stats.dynamic_renders;
        return MakeLookupForSlot(slot_idx);
    }
    slot_idx = AllocateOrEvictSlot();
    if (slot_idx == kVsmInvalidSlot) {
        ++m_stats.pool_exhausted;
        return std::nullopt;
    }
    PhysicalSlot& s = m_pool[slot_idx];
    s.flat_page_index = static_cast<u32>(flat_idx);
    s.last_used_frame = s.visible_frame = m_frame_index;
    s.resident = true;
    s.static_valid = false;
    s.dynamic_dirty = has_dynamic_casters;
    m_page_to_slot[flat_idx] = slot_idx;
    LruPushFront(slot_idx);
    m_stats.resident_pages = ++m_resident_count;
    m_stats.free_pages = static_cast<u32>(m_free_slots.size());
    ++m_stats.cache_misses;
    ++m_stats.static_renders;
    if (has_dynamic_casters) ++m_stats.dynamic_renders;
    return MakeLookupForSlot(slot_idx);
}

u32 VirtualShadowMap::MarkWorldRectVisible(Vec2 world_min_xz, Vec2 world_max_xz, bool has_dynamic_casters) noexcept {
    if (!Enabled()) return 0u;
    const Vec2 lo{std::min(world_min_xz.x, world_max_xz.x), std::min(world_min_xz.y, world_max_xz.y)};
    const Vec2 hi{std::max(world_min_xz.x, world_max_xz.x), std::max(world_min_xz.y, world_max_xz.y)};
    for (u32 lvl = 0u; lvl < m_config.clipmap_levels; ++lvl) {
        const auto min_k = WorldToPageKey(lvl, lo);
        const auto max_k = WorldToPageKey(lvl, hi);
        if (!min_k.has_value() || !max_k.has_value()) continue;
        u32 marked = 0u;
        for (u32 py = min_k->page_y; py <= max_k->page_y; ++py)
            for (u32 px = min_k->page_x; px <= max_k->page_x; ++px)
                if (MarkPageVisible({lvl, px, py}, has_dynamic_casters).has_value()) ++marked;
        return marked;
    }
    return 0u;
}

u32 VirtualShadowMap::InvalidateStaticRect(u32 level, VsmPageRect rect) noexcept {
    const u32 axis = m_config.pages_per_axis;
    const u32 lvl_count = m_config.clipmap_levels;
    return Enabled() ? InvalidateRectPages(axis, lvl_count, m_page_to_slot, level, rect, true, m_pool) : 0u;
}
u32 VirtualShadowMap::InvalidateDynamicRect(u32 level, VsmPageRect rect) noexcept {
    const u32 axis = m_config.pages_per_axis;
    const u32 lvl_count = m_config.clipmap_levels;
    return Enabled() ? InvalidateRectPages(axis, lvl_count, m_page_to_slot, level, rect, false, m_pool) : 0u;
}
u32 VirtualShadowMap::InvalidateWorldRect(Vec2 min_xz, Vec2 max_xz, bool static_moved) noexcept {
    if (!Enabled()) return 0u;
    const Vec2 lo{std::min(min_xz.x, max_xz.x), std::min(min_xz.y, max_xz.y)};
    const Vec2 hi{std::max(min_xz.x, max_xz.x), std::max(min_xz.y, max_xz.y)};
    u32 count = 0u;
    for (u32 lvl = 0u; lvl < m_config.clipmap_levels; ++lvl) {
        const auto a = WorldToPageKey(lvl, lo);
        const auto b = WorldToPageKey(lvl, hi);
        if (!a || !b) continue;
        const VsmPageRect r{a->page_x, a->page_y, b->page_x + 1u, b->page_y + 1u};
        count += static_moved ? InvalidateStaticRect(lvl, r) : InvalidateDynamicRect(lvl, r);
    }
    return count;
}
void VirtualShadowMap::MarkPageRendered(VsmPageKey key, bool rendered_static, bool rendered_dynamic) noexcept {
    if (!Enabled() || !IsValidKey(key)) return;
    const u32 slot_idx = m_page_to_slot[FlatPageIndex(key)];
    if (slot_idx == kVsmInvalidSlot) return;
    if (rendered_static) m_pool[slot_idx].static_valid = true;
    if (rendered_dynamic) m_pool[slot_idx].dynamic_dirty = false;
}
Opt<VsmPageLookup> VirtualShadowMap::Lookup(VsmPageKey key) const noexcept {
    if (!Enabled() || !IsValidKey(key)) return std::nullopt;
    const u32 slot_idx = m_page_to_slot[FlatPageIndex(key)];
    return (slot_idx != kVsmInvalidSlot) ? Opt<VsmPageLookup>{MakeLookupForSlot(slot_idx)} : std::nullopt;
}
Opt<VsmPageLookup> VirtualShadowMap::LookupWorldPosition(Vec3 world_pos) const noexcept {
    if (!Enabled()) return std::nullopt;
    for (u32 lvl = 0u; lvl < m_config.clipmap_levels; ++lvl)
        if (const auto key = WorldToPageKey(lvl, Vec2{world_pos.x, world_pos.z}))
            if (const auto hit = Lookup(*key)) return hit;
    return std::nullopt;
}
u32 VirtualShadowMap::PackPageTableEntry(VsmPageKey key) const noexcept {
    const auto hit = Lookup(key);
    return hit ? PackVsmPageTableEntry(*hit) : 0u;
}
Opt<VsmPageKey> VirtualShadowMap::WorldToPageKey(u32 level, Vec2 xz) const noexcept {
    if (!Enabled() || level >= m_config.clipmap_levels || !std::isfinite(xz.x) || !std::isfinite(xz.y))
        return std::nullopt;
    const f32 half = LevelHalfExtent(level);
    const f32 span = half * kLevelExtentScale;
    const f32 axis = static_cast<f32>(m_config.pages_per_axis);
    const Vec2 org{Vec2{static_cast<f32>(m_level_origins[level].x), static_cast<f32>(m_level_origins[level].y)} *
                       (span / axis) -
                   Vec2{half}};
    const Vec2 uv = (xz - org) / span;
    if (uv.x < 0.0f || uv.x >= 1.0f || uv.y < 0.0f || uv.y >= 1.0f) return std::nullopt;
    const u32 max_p = m_config.pages_per_axis - 1u;
    return VsmPageKey{level, std::min(static_cast<u32>(uv.x * axis), max_p),
                      std::min(static_cast<u32>(uv.y * axis), max_p)};
}
f32 VirtualShadowMap::LevelHalfExtent(u32 level) const noexcept {
    return m_config.base_half_extent * static_cast<f32>(1u << std::min(level, kVsmMaxClipmapLevels));
}
bool VirtualShadowMap::IsValidKey(VsmPageKey k) const noexcept {
    return k.level < m_config.clipmap_levels && k.page_x < m_config.pages_per_axis &&
           k.page_y < m_config.pages_per_axis;
}
usize VirtualShadowMap::FlatPageIndex(VsmPageKey k) const noexcept {
    const usize axis = m_config.pages_per_axis;
    return (static_cast<usize>(k.level) * axis + k.page_y) * axis + k.page_x;
}
VsmPageLookup VirtualShadowMap::MakeLookupForSlot(u32 s) const noexcept {
    const u32 px = s % m_config.atlas_pages_per_axis;
    const u32 py = s / m_config.atlas_pages_per_axis;
    const f32 inv = 1.0f / static_cast<f32>(m_config.atlas_pages_per_axis);
    return {s,
            UVec2{px, py},
            Vec2{static_cast<f32>(px), static_cast<f32>(py)} * inv,
            Vec2{static_cast<f32>(px + 1u), static_cast<f32>(py + 1u)} * inv,
            m_pool[s].static_valid,
            m_pool[s].dynamic_dirty};
}
u32 VirtualShadowMap::AllocateOrEvictSlot() noexcept {
    if (!m_free_slots.empty()) {
        const u32 s = m_free_slots.back();
        m_free_slots.pop_back();
        return s;
    }
    for (u32 c = m_lru_tail; c != kVsmInvalidSlot; c = m_pool[c].lru_prev) {
        if (m_pool[c].visible_frame >= m_frame_index) continue;
        LruRemove(c);
        ReleaseSlotMapping(c);
        ++m_stats.evictions;
        return c;
    }
    return kVsmInvalidSlot;
}
void VirtualShadowMap::LruRemove(u32 s) noexcept {
    PhysicalSlot& slot = m_pool[s];
    (slot.lru_prev != kVsmInvalidSlot ? m_pool[slot.lru_prev].lru_next : m_lru_head) = slot.lru_next;
    (slot.lru_next != kVsmInvalidSlot ? m_pool[slot.lru_next].lru_prev : m_lru_tail) = slot.lru_prev;
    slot.lru_prev = slot.lru_next = kVsmInvalidSlot;
}
void VirtualShadowMap::LruPushFront(u32 s) noexcept {
    m_pool[s].lru_prev = kVsmInvalidSlot;
    m_pool[s].lru_next = m_lru_head;
    (m_lru_head != kVsmInvalidSlot ? m_pool[m_lru_head].lru_prev : m_lru_tail) = s;
    m_lru_head = s;
}
void VirtualShadowMap::LruTouch(u32 s) noexcept {
    if (m_lru_head == s) return;
    LruRemove(s);
    LruPushFront(s);
}
void VirtualShadowMap::ReleaseSlotMapping(u32 s) noexcept {
    PhysicalSlot& slot = m_pool[s];
    if (slot.flat_page_index < m_page_to_slot.size()) m_page_to_slot[slot.flat_page_index] = kVsmInvalidSlot;
    slot.flat_page_index = kVsmInvalidSlot;
    slot.resident = slot.static_valid = slot.dynamic_dirty = false;
    if (m_resident_count > 0u) --m_resident_count;
}

} // namespace client
