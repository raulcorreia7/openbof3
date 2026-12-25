#pragma once

// Unified 4-lifetime memory context: FrameArena, Scene/Area Arena, 2-slot TLS Scratch, and Heap boundary.

#include <engine/core/memory/arena.hpp>

namespace core::memory {

struct MemoryContextConfig {
    static constexpr usize kDefaultFrameReserveBytes = kDefaultFrameReservePerBuffer;
    static constexpr usize kDefaultSceneReserveBytes = kDefaultAreaReserveBytes;
    static constexpr usize kDefaultCommitGranularity = kDefaultVirtualCommitGranularity;

    usize frame_reserve_bytes = kDefaultFrameReserveBytes;
    usize scene_reserve_bytes = kDefaultSceneReserveBytes;
    usize commit_granularity = kDefaultCommitGranularity;
};

struct MemoryTelemetry {
    u64 frame_index = 0u;
    usize frame_used = 0u;
    usize frame_committed = 0u;
    usize frame_high_water = 0u;
    usize previous_frame_used = 0u;
    u64 scene_generation = 0u;
    usize scene_used = 0u;
    usize scene_committed = 0u;
    usize scene_high_water = 0u;
};

class MemoryContext {
public:
    explicit MemoryContext(MemoryContextConfig config = {}) noexcept;
    ~MemoryContext() = default;

    MemoryContext(const MemoryContext&) = delete;
    MemoryContext& operator=(const MemoryContext&) = delete;

    [[nodiscard]] static ArenaTemp Scratch(Span<const Arena* const> conflicts = {}) noexcept {
        return core::memory::Scratch(conflicts);
    }

    void BeginFrame(bool decommit_excess = false) noexcept;

    [[nodiscard]] void* FrameAlloc(usize size, usize alignment = kDefaultAlign) noexcept {
        return m_frame_arena.Current().AllocBytes(size, alignment);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* FrameAllocTyped(usize count = 1u) noexcept {
        return m_frame_arena.Current().Push<T>(count);
    }

    [[nodiscard]] FrameArena& FrameBuffers() noexcept { return m_frame_arena; }
    [[nodiscard]] const FrameArena& FrameBuffers() const noexcept { return m_frame_arena; }

    [[nodiscard]] void* SceneAlloc(usize size, usize alignment = kDefaultAlign) noexcept {
        return m_scene_arena.AllocBytes(size, alignment);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* SceneAllocTyped(usize count = 1u) noexcept {
        return m_scene_arena.Push<T>(count);
    }

    void ResetScene(bool decommit_excess = true) noexcept;

    [[nodiscard]] Arena& SceneArena() noexcept { return m_scene_arena; }
    [[nodiscard]] const Arena& SceneArena() const noexcept { return m_scene_arena; }
    [[nodiscard]] u64 SceneGeneration() const noexcept { return m_scene_generation; }

    [[nodiscard]] static void* HeapAlloc(usize size, usize alignment = kDefaultAlign) noexcept {
        return core::HeapAlloc(size, alignment);
    }

    static void HeapFree(void* ptr) noexcept { core::HeapFree(ptr); }

    [[nodiscard]] MemoryTelemetry Telemetry() const noexcept;

private:
    FrameArena m_frame_arena;
    Arena m_scene_arena;
    u64 m_scene_generation = 0u;
};

} // namespace core::memory

namespace core {

using memory::MemoryContext;
using memory::MemoryContextConfig;
using memory::MemoryTelemetry;

} // namespace core
