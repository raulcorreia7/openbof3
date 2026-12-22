#pragma once

#include <engine/base/arena_basic.hpp>
#include <engine/base/arena_concepts.hpp>
#include <engine/base/arena_pmr.hpp>
#include <engine/base/arena_storage.hpp>

#include <array>
#include <utility>

namespace core {

// A scratch lease must be acquired, used and released on the same thread.
class ScratchGuard {
public:
    explicit ScratchGuard(VirtualArena& arena) noexcept : arena_(&arena), mark_(arena.mark()) {}
    ~ScratchGuard() noexcept {
        if (arena_) arena_->rewind(mark_);
        if (busy_) *busy_ = false;
    }

    ScratchGuard(const ScratchGuard&) = delete;
    ScratchGuard& operator=(const ScratchGuard&) = delete;
    ScratchGuard(ScratchGuard&& other) noexcept
        : arena_(std::exchange(other.arena_, nullptr)), mark_(other.mark_), busy_(std::exchange(other.busy_, nullptr)) {
    }

    [[nodiscard]] VirtualArena& arena() noexcept { return *arena_; }

private:
    friend ScratchGuard acquire_scratch(Span<const VirtualArena*> conflicts);
    ScratchGuard(VirtualArena& arena, bool& busy) noexcept : ScratchGuard(arena) {
        busy_ = &busy;
        busy = true;
    }

    VirtualArena* arena_;
    ArenaMark mark_;
    bool* busy_{};
};

// Two slots are inline. A new peak nesting depth allocates a stable slot once per thread.
[[nodiscard]] ScratchGuard acquire_scratch(Span<const VirtualArena*> conflicts = {});

// Swapping frames retains the previous frame until the next swap.
class FrameArena {
public:
    explicit FrameArena(usize reserve_per_buffer = usize{32} * 1024 * 1024,
                        usize commit_granularity = usize{64} * 1024) noexcept;

    FrameArena(const FrameArena&) = delete;
    FrameArena& operator=(const FrameArena&) = delete;

    [[nodiscard]] VirtualArena& current() noexcept { return buffers_[active_]; }
    [[nodiscard]] const VirtualArena& current() const noexcept { return buffers_[active_]; }
    [[nodiscard]] VirtualArena& previous() noexcept { return buffers_[1 - active_]; }
    [[nodiscard]] const VirtualArena& previous() const noexcept { return buffers_[1 - active_]; }

    void swap(bool decommit_excess = false) noexcept;

    [[nodiscard]] u64 frame_index() const noexcept { return frame_index_; }

private:
    std::array<VirtualArena, 2> buffers_;
    usize active_ = 0;
    u64 frame_index_ = 0;
};

// Tier-5: Engine-owned aligned heap boundary (backed by system | mimalloc | rpmalloc).
[[nodiscard]] void* engine_alloc(usize size, usize align = kDefaultAlign) noexcept;
void engine_free(void* ptr) noexcept;
void engine_purge_memory() noexcept;

} // namespace core
