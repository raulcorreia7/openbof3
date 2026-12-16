#pragma once

// Unified 5-tier arena + TLSF memory context for frame scratch, scene/area reset, and bounded staging.
//   Tier 1: VirtualArena (VM reserve + 64 KiB commit)
//   Tier 2: ScratchGuard / acquire_scratch() (dual thread-local scratch with conflict avoidance)
//   Tier 3: FrameArena (ping-pong A/B per-frame allocator)
//   Tier 4: AreaArena (scene reset) + PoolArena<T> (generational handles) + TlsfPool (O(1) bounded pool)
//   Tier 5: engine_alloc / engine_free (aligned engine heap boundary)

#include <engine/core/arena.hpp>
#include <engine/core/tlsf_pool.hpp>

namespace engine::core {

struct MemoryContextConfig {
    usize frame_reserve_bytes = usize{8} * 1024 * 1024;
    usize scene_reserve_bytes = usize{16} * 1024 * 1024;
    usize commit_granularity = usize{64} * 1024;
    usize tlsf_capacity_bytes = usize{2} * 1024 * 1024;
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
    [[nodiscard]] static ScratchGuard scratch(Span<const VirtualArena*> conflicts = {}) noexcept {
        return acquire_scratch(conflicts);
    }

    // Tier-3 ping-pong frame arena lifecycle.
    void begin_frame(bool decommit_excess = false) noexcept;

    [[nodiscard]] void* frame_alloc(usize size, usize alignment = kDefaultAlign) noexcept {
        return frame_arena_.current().alloc_bytes(size, alignment);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* frame_alloc_typed(usize count = 1) noexcept {
        return frame_arena_.current().alloc<T>(count);
    }

    [[nodiscard]] FrameArena& frame_arena() noexcept { return frame_arena_; }
    [[nodiscard]] const FrameArena& frame_arena() const noexcept { return frame_arena_; }

    // Tier-4a scene/area arena lifecycle.
    [[nodiscard]] void* scene_alloc(usize size, usize alignment = kDefaultAlign) noexcept {
        return scene_arena_.alloc_bytes(size, alignment);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* scene_alloc_typed(usize count = 1) noexcept {
        return scene_arena_.alloc<T>(count);
    }

    void reset_scene(bool decommit_excess = true) noexcept;

    [[nodiscard]] AreaArena& scene_arena() noexcept { return scene_arena_; }
    [[nodiscard]] const AreaArena& scene_arena() const noexcept { return scene_arena_; }
    [[nodiscard]] u64 scene_generation() const noexcept { return scene_generation_; }

    // Call tlsf_pool() before a time-critical loop. Staging worlds that never
    // use TLSF still report the full usable capacity without touching its pages.
    [[nodiscard]] void* tlsf_alloc(usize size, usize alignment = kDefaultAlign) noexcept {
        return tlsf_pool().alloc(size, alignment);
    }

    void tlsf_free(void* ptr) noexcept { tlsf_pool_.free(ptr); }

    [[nodiscard]] TlsfPool& tlsf_pool() noexcept {
        if (tlsf_pool_.base_ == nullptr) tlsf_pool_.initialize();
        return tlsf_pool_;
    }
    [[nodiscard]] const TlsfPool& tlsf_pool() const noexcept { return tlsf_pool_; }

    // Tier-5 aligned engine heap boundary.
    [[nodiscard]] static void* heap_alloc(usize size, usize alignment = kDefaultAlign) noexcept {
        return engine_alloc(size, alignment);
    }

    static void heap_free(void* ptr) noexcept { engine_free(ptr); }

    [[nodiscard]] MemoryTelemetry telemetry() const noexcept;

private:
    FrameArena frame_arena_;
    AreaArena scene_arena_;
    TlsfPool tlsf_pool_;
    u64 scene_generation_ = 0;
};

} // namespace engine::core
