#include <engine/core/arena.hpp>

#include "arena_vm.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <utility>

#if defined(ENGINE_ALLOCATOR_MIMALLOC)
#include <mimalloc.h>
#elif defined(ENGINE_ALLOCATOR_RPMALLOC)
#include <rpmalloc.h>
#endif

namespace engine::core {

namespace {

[[nodiscard]] usize align_up_checked(usize value, usize alignment) noexcept {
    if (alignment == 0) return value;
    const usize rem = value % alignment;
    if (rem == 0) return value;
    const usize add = alignment - rem;
    if (value > std::numeric_limits<usize>::max() - add) return 0;
    return value + add;
}

} // namespace

VirtualArena::VirtualArena(VirtualArenaConfig config) noexcept
    : debug_name_(config.debug_name ? config.debug_name : "arena"), tag_(config.tag) {
    const usize page = detail::vm_page_size();
    const usize gran = std::max(config.commit_granularity, page);
    commit_granularity_ = align_up_checked(gran, page);
    if (commit_granularity_ == 0) commit_granularity_ = page;

    const usize requested = config.reserve_bytes > 0 ? config.reserve_bytes : commit_granularity_;
    const usize aligned_reserve = align_up_checked(requested, commit_granularity_);
    if (aligned_reserve == 0) return;

    void* mem = detail::vm_reserve(aligned_reserve);
    if (mem == nullptr) return;

    base_ = static_cast<byte*>(mem);
    reserved_ = aligned_reserve;
    committed_ = 0;
    offset_ = 0;
    high_water_ = 0;
}

VirtualArena::~VirtualArena() noexcept {
    if (base_ != nullptr && reserved_ > 0) {
        if (committed_ > 0) {
            asan_unpoison_region(base_, committed_);
        }
        detail::vm_release(base_, reserved_);
    }
}

VirtualArena::VirtualArena(VirtualArena&& other) noexcept
    : base_(std::exchange(other.base_, nullptr)),
      reserved_(std::exchange(other.reserved_, 0)),
      committed_(std::exchange(other.committed_, 0)),
      commit_granularity_(other.commit_granularity_),
      offset_(std::exchange(other.offset_, 0)),
      high_water_(std::exchange(other.high_water_, 0)),
      debug_name_(other.debug_name_),
      tag_(other.tag_) {}

VirtualArena& VirtualArena::operator=(VirtualArena&& other) noexcept {
    if (this == &other) return *this;
    if (base_ != nullptr && reserved_ > 0) {
        if (committed_ > 0) {
            asan_unpoison_region(base_, committed_);
        }
        detail::vm_release(base_, reserved_);
    }
    base_ = std::exchange(other.base_, nullptr);
    reserved_ = std::exchange(other.reserved_, 0);
    committed_ = std::exchange(other.committed_, 0);
    commit_granularity_ = other.commit_granularity_;
    offset_ = std::exchange(other.offset_, 0);
    high_water_ = std::exchange(other.high_water_, 0);
    debug_name_ = other.debug_name_;
    tag_ = other.tag_;
    return *this;
}

void* VirtualArena::alloc_bytes(usize size, usize alignment) noexcept {
    if (base_ == nullptr || !is_power_of_two(alignment)) return nullptr;

    const uptr base_addr = reinterpret_cast<uptr>(base_);
    const uptr cur_addr = base_addr + offset_;
    const uptr mask = static_cast<uptr>(alignment - 1);
    if (cur_addr > std::numeric_limits<uptr>::max() - mask) return nullptr;
    const uptr aligned_addr = (cur_addr + mask) & ~mask;
    const usize aligned_offset = static_cast<usize>(aligned_addr - base_addr);
    if (aligned_offset > reserved_ || size > reserved_ - aligned_offset) return nullptr;

    const usize end_offset = aligned_offset + size;
    if (end_offset > committed_) {
        usize new_committed = align_up_checked(end_offset, commit_granularity_);
        if (new_committed == 0 || new_committed > reserved_) {
            new_committed = reserved_;
        }
        const usize commit_delta = new_committed - committed_;
        if (!detail::vm_commit(base_ + committed_, commit_delta)) {
            return nullptr;
        }
        asan_poison_region(base_ + committed_, commit_delta);
        committed_ = new_committed;
    }

    byte* const ptr = base_ + aligned_offset;
    asan_unpoison_region(ptr, size);
    offset_ = end_offset;
    if (offset_ > high_water_) high_water_ = offset_;
    return ptr;
}

void VirtualArena::rewind(LinearArena::Mark saved) noexcept {
    if (saved.offset < offset_) {
        if (base_ != nullptr) {
            asan_poison_region(base_ + saved.offset, offset_ - saved.offset);
        }
        offset_ = saved.offset;
    }
}

void VirtualArena::reset(bool decommit_excess) noexcept {
    if (base_ != nullptr && offset_ > 0) {
        asan_poison_region(base_, offset_);
    }
    offset_ = 0;
    if (decommit_excess && base_ != nullptr && committed_ > 0) {
        asan_unpoison_region(base_, committed_);
        if (detail::vm_decommit(base_, committed_)) {
            committed_ = 0;
        }
    }
}

ScratchGuard acquire_scratch(Span<const IVirtualArena*> conflicts) noexcept {
    thread_local std::array<VirtualArena, 2> tls_scratch{
        VirtualArena{VirtualArenaConfig{usize{64} * 1024 * 1024, usize{64} * 1024, "scratch_0", MemTag::Scratch}},
        VirtualArena{VirtualArenaConfig{usize{64} * 1024 * 1024, usize{64} * 1024, "scratch_1", MemTag::Scratch}},
    };

    for (VirtualArena& candidate : tls_scratch) {
        const IVirtualArena* ptr = &candidate;
        bool has_conflict = false;
        for (const IVirtualArena* conflict : conflicts) {
            if (conflict == ptr) {
                has_conflict = true;
                break;
            }
        }
        if (!has_conflict) {
            return ScratchGuard{candidate};
        }
    }

    return ScratchGuard{tls_scratch[0]};
}

FrameArena::FrameArena(usize reserve_per_buffer, usize commit_granularity) noexcept
    : buffers_{
          VirtualArena{VirtualArenaConfig{reserve_per_buffer, commit_granularity, "frame_a", MemTag::Frame}},
          VirtualArena{VirtualArenaConfig{reserve_per_buffer, commit_granularity, "frame_b", MemTag::Frame}},
      } {}

void FrameArena::swap(bool decommit_excess) noexcept {
    active_ = 1 - active_;
    ++frame_index_;
    buffers_[active_].reset(decommit_excess);
}

FrameArena& global_frame_arena() noexcept {
    static FrameArena instance{};
    return instance;
}

IVirtualArena& current_frame_arena() noexcept {
    return global_frame_arena().current();
}

void* engine_alloc(usize size, usize align) noexcept {
    if (!is_power_of_two(align)) return nullptr;
    const usize eff_align = std::max(align, alignof(void*));
    const usize req_size = size == 0 ? eff_align : size;
#if defined(ENGINE_ALLOCATOR_MIMALLOC)
    return mi_malloc_aligned(req_size, eff_align);
#elif defined(ENGINE_ALLOCATOR_RPMALLOC)
    static const bool rp_init = []() {
        rpmalloc_initialize();
        return true;
    }();
    (void)rp_init;
    return rpaligned_alloc(eff_align, req_size);
#else
    const usize rounded = align_up_checked(req_size, eff_align);
    if (rounded == 0) return nullptr;
    return std::aligned_alloc(eff_align, rounded);
#endif
}

void engine_free(void* ptr) noexcept {
#if defined(ENGINE_ALLOCATOR_MIMALLOC)
    mi_free(ptr);
#elif defined(ENGINE_ALLOCATOR_RPMALLOC)
    rpfree(ptr);
#else
    std::free(ptr);
#endif
}

void engine_purge_memory() noexcept {
#if defined(ENGINE_ALLOCATOR_MIMALLOC)
    mi_collect(true);
#elif defined(ENGINE_ALLOCATOR_RPMALLOC)
    rpmalloc_thread_collect();
#endif
}

} // namespace engine::core
