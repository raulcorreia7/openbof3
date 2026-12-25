#pragma once

#include <engine/core/memory/arena_basic.hpp>
#include <engine/core/memory/arena_concepts.hpp>
#include <engine/core/memory/arena_pmr.hpp>
#include <engine/core/memory/arena_storage.hpp>

#include <array>
#include <utility>

namespace core {

// A scratch lease must be acquired, used and released on the same thread.
class ScratchGuard {
public:
    explicit ScratchGuard(VirtualArena& arena) noexcept : m_arena(&arena), m_mark(arena.Mark()) {}
    ~ScratchGuard() noexcept {
        if (m_arena) m_arena->Rewind(m_mark);
        if (m_busy) *m_busy = false;
    }

    ScratchGuard(const ScratchGuard&) = delete;
    ScratchGuard& operator=(const ScratchGuard&) = delete;
    ScratchGuard(ScratchGuard&& other) noexcept
        : m_arena(std::exchange(other.m_arena, nullptr)), m_mark(other.m_mark),
          m_busy(std::exchange(other.m_busy, nullptr)) {}

    [[nodiscard]] VirtualArena& Arena() noexcept { return *m_arena; }

private:
    friend ScratchGuard AcquireScratch(Span<const VirtualArena*> conflicts);
    ScratchGuard(VirtualArena& arena, bool& busy) noexcept : ScratchGuard(arena) {
        m_busy = &busy;
        busy = true;
    }

    VirtualArena* m_arena;
    ArenaMark m_mark;
    bool* m_busy{};
};

// Two slots are inline. A new peak nesting depth allocates a stable slot once per thread.
[[nodiscard]] ScratchGuard AcquireScratch(Span<const VirtualArena*> conflicts = {});

// Swapping frames retains the previous frame until the next swap.
class FrameArena {
public:
    static constexpr usize kDefaultReservePerBuffer = usize{32} * kBytesPerMiB;
    static constexpr usize kDefaultCommitGranularity = kDefaultVirtualCommitGranularity;

    explicit FrameArena(usize reserve_per_buffer = kDefaultReservePerBuffer,
                        usize commit_granularity = kDefaultCommitGranularity) noexcept;

    FrameArena(const FrameArena&) = delete;
    FrameArena& operator=(const FrameArena&) = delete;

    [[nodiscard]] VirtualArena& Current() noexcept { return m_buffers[m_active]; }
    [[nodiscard]] const VirtualArena& Current() const noexcept { return m_buffers[m_active]; }
    [[nodiscard]] VirtualArena& Previous() noexcept { return m_buffers[1 - m_active]; }
    [[nodiscard]] const VirtualArena& Previous() const noexcept { return m_buffers[1 - m_active]; }

    void swap(bool decommit_excess = false) noexcept;

    [[nodiscard]] u64 FrameIndex() const noexcept { return m_frame_index; }

private:
    std::array<VirtualArena, 2> m_buffers;
    usize m_active = 0;
    u64 m_frame_index = 0;
};

// Tier-5: Aligned heap boundary (backed by system | mimalloc | rpmalloc).
[[nodiscard]] void* HeapAlloc(usize size, usize align = kDefaultAlign) noexcept;
void HeapFree(void* ptr) noexcept;
void PurgeHeapMemory() noexcept;

} // namespace core
