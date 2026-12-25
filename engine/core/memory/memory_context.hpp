#pragma once

// Unified 5-tier arena + TLSF memory context for frame scratch, scene/area reset, and bounded staging.
//   Tier 1: VirtualArena (VM reserve + 64 KiB commit)
//   Tier 2: ScratchGuard / acquire_scratch() (thread-local leases with conflict avoidance)
//   Tier 3: FrameArena (ping-pong A/B per-frame allocator)
//   Tier 4: AreaArena (scene reset) + PoolArena<T> (generational handles) + TLSFPool (O(1) bounded pool)
//   Tier 5: core::HeapAlloc / core::HeapFree (aligned heap boundary)

#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/tlsf_pool.hpp>

namespace core {

struct MemoryContextConfig {
    static constexpr usize kDefaultFrameReserveBytes = usize{8} * kBytesPerMiB;
    static constexpr usize kDefaultSceneReserveBytes = usize{16} * kBytesPerMiB;
    static constexpr usize kDefaultCommitGranularity = kDefaultVirtualCommitGranularity;
    static constexpr usize kDefaultTlsfCapacityBytes = usize{2} * kBytesPerMiB;

    usize frame_reserve_bytes = kDefaultFrameReserveBytes;
    usize scene_reserve_bytes = kDefaultSceneReserveBytes;
    usize commit_granularity = kDefaultCommitGranularity;
    usize tlsf_capacity_bytes = kDefaultTlsfCapacityBytes;
};

struct MemoryTelemetry {
    u64 frame_index = 0;
    usize frame_used = 0;
    usize frame_committed = 0;
    usize frame_high_water = 0;
    usize previous_frame_used = 0;
    u64 scene_generation = 0;
    usize scene_used = 0;
    usize scene_committed = 0;
    usize scene_high_water = 0;
    usize tlsf_used = 0;
    usize tlsf_capacity = 0;
    usize tlsf_live_blocks = 0;
};

class MemoryContext {
public:
    explicit MemoryContext(MemoryContextConfig config = {}) noexcept;
    ~MemoryContext() = default;

    MemoryContext(const MemoryContext&) = delete;
    MemoryContext& operator=(const MemoryContext&) = delete;

    // Tier-2 thread-local scratch (zero aliasing with caller-supplied conflict arenas).
    [[nodiscard]] static ScratchGuard Scratch(Span<const VirtualArena*> conflicts = {}) {
        return AcquireScratch(conflicts);
    }

    // Tier-3 ping-pong frame arena lifecycle.
    void BeginFrame(bool decommit_excess = false) noexcept;

    [[nodiscard]] void* FrameAlloc(usize size, usize alignment = kDefaultAlign) noexcept {
        return m_frame_arena.Current().AllocBytes(size, alignment);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* FrameAllocTyped(usize count = 1) noexcept {
        return m_frame_arena.Current().Alloc<T>(count);
    }

    [[nodiscard]] core::FrameArena& FrameBuffers() noexcept { return m_frame_arena; }
    [[nodiscard]] const core::FrameArena& FrameBuffers() const noexcept { return m_frame_arena; }

    // Tier-4a scene/area arena lifecycle.
    [[nodiscard]] void* SceneAlloc(usize size, usize alignment = kDefaultAlign) noexcept {
        return m_scene_arena.AllocBytes(size, alignment);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* SceneAllocTyped(usize count = 1) noexcept {
        return m_scene_arena.Alloc<T>(count);
    }

    void ResetScene(bool decommit_excess = true) noexcept;

    [[nodiscard]] AreaArena& SceneArena() noexcept { return m_scene_arena; }
    [[nodiscard]] const AreaArena& SceneArena() const noexcept { return m_scene_arena; }
    [[nodiscard]] u64 SceneGeneration() const noexcept { return m_scene_generation; }

    // Call tlsf_pool() before a time-critical loop. Staging worlds that never
    // use TLSF still report the full usable capacity without touching its pages.
    [[nodiscard]] void* TlsfAlloc(usize size, usize alignment = kDefaultAlign) noexcept {
        return TlsfPool().Alloc(size, alignment);
    }

    void TlsfFree(void* ptr) noexcept { m_tlsf_pool.Free(ptr); }

    [[nodiscard]] TLSFPool& TlsfPool() noexcept {
        if (m_tlsf_pool.m_base == nullptr) m_tlsf_pool.Initialize();
        return m_tlsf_pool;
    }
    [[nodiscard]] const TLSFPool& TlsfPool() const noexcept { return m_tlsf_pool; }

    // Tier-5 aligned heap boundary.
    [[nodiscard]] static void* HeapAlloc(usize size, usize alignment = kDefaultAlign) noexcept {
        return core::HeapAlloc(size, alignment);
    }

    static void HeapFree(void* ptr) noexcept { core::HeapFree(ptr); }

    [[nodiscard]] MemoryTelemetry Telemetry() const noexcept;

private:
    FrameArena m_frame_arena;
    AreaArena m_scene_arena;
    TLSFPool m_tlsf_pool;
    u64 m_scene_generation = 0;
};

} // namespace core
