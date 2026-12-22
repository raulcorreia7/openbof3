#include <engine/core/arena.hpp>
#include <foundation/base/checked.hpp>

#include "arena_vm.hpp"

#include <algorithm>
#include <forward_list>
#include <utility>

#if defined(ENGINE_ALLOCATOR_MIMALLOC)
  #include <mimalloc.h>
#endif

namespace engine::core {

VirtualStorage::VirtualStorage(VirtualArenaConfig config) noexcept
    : debug_name_(config.debug_name ? config.debug_name : "arena"), tag_(config.tag) {
    const usize page = detail::vm_page_size();
    const usize gran = std::max(config.commit_granularity, page);
    commit_granularity_ = foundation::base::checked_align_up(gran, page).value_or(0);
    if (commit_granularity_ == 0) commit_granularity_ = page;

    const usize requested = config.reserve_bytes > 0 ? config.reserve_bytes : commit_granularity_;
    const usize aligned_reserve = foundation::base::checked_align_up(requested, commit_granularity_).value_or(0);
    if (aligned_reserve == 0) return;

    void* mem = detail::vm_reserve(aligned_reserve);
    if (mem == nullptr) return;

    base_ = static_cast<byte*>(mem);
    reserved_ = aligned_reserve;
}

void VirtualStorage::release() noexcept {
    if (!base_) return;
    asan_unpoison_region(base_, committed_);
    detail::vm_release(base_, reserved_);
    base_ = nullptr;
    reserved_ = 0;
    committed_ = 0;
}

VirtualStorage::VirtualStorage(VirtualStorage&& other) noexcept
    : base_(std::exchange(other.base_, nullptr)), reserved_(std::exchange(other.reserved_, 0)),
      committed_(std::exchange(other.committed_, 0)), commit_granularity_(other.commit_granularity_),
      debug_name_(other.debug_name_), tag_(other.tag_) {}

VirtualStorage& VirtualStorage::operator=(VirtualStorage&& other) noexcept {
    if (this == &other) return *this;
    release();
    base_ = std::exchange(other.base_, nullptr);
    reserved_ = std::exchange(other.reserved_, 0);
    committed_ = std::exchange(other.committed_, 0);
    commit_granularity_ = other.commit_granularity_;
    debug_name_ = other.debug_name_;
    tag_ = other.tag_;
    return *this;
}

bool VirtualStorage::commit_to(usize end) noexcept {
    const usize next = foundation::base::checked_align_up(end, commit_granularity_).value_or(reserved_);
    const usize bytes = std::min(next, reserved_) - committed_;
    if (!detail::vm_commit(base_ + committed_, bytes)) return false;
    asan_poison_region(base_ + committed_, bytes);
    committed_ += bytes;
    return true;
}

void VirtualStorage::on_reset(bool decommit_excess) noexcept {
    if (decommit_excess && base_ != nullptr && committed_ > 0) {
        if (detail::vm_decommit(base_, committed_)) {
            asan_unpoison_region(base_, committed_);
            committed_ = 0;
        } else {
            asan_poison_region(base_, committed_);
        }
    }
}

ScratchGuard acquire_scratch(Span<const VirtualArena*> conflicts) {
    struct Slot {
        VirtualArena arena{VirtualArenaConfig{usize{64} * 1024 * 1024, usize{64} * 1024, "scratch", MemTag::Scratch}};
        bool busy{};
    };
    thread_local std::array<Slot, 2> local;
    const auto available = [conflicts](const Slot& slot) {
        return !slot.busy && !std::ranges::contains(conflicts, &slot.arena);
    };
    for (auto& slot : local)
        if (available(slot)) return ScratchGuard{slot.arena, slot.busy};

    // Keep references stable if an inner operation requires another slot.
    thread_local std::forward_list<Slot> overflow;
    for (auto& slot : overflow)
        if (available(slot)) return ScratchGuard{slot.arena, slot.busy};
    auto& slot = overflow.emplace_front();
    return ScratchGuard{slot.arena, slot.busy};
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

void* engine_alloc(usize size, usize align) noexcept {
    if (!is_power_of_two(align)) return nullptr;
    const usize eff_align = std::max(align, alignof(void*));
    const usize req_size = size == 0 ? eff_align : size;
#if defined(ENGINE_ALLOCATOR_MIMALLOC)
    return mi_malloc_aligned(req_size, eff_align);
#else
    return detail::aligned_allocate(req_size, eff_align);
#endif
}

void engine_free(void* ptr) noexcept {
#if defined(ENGINE_ALLOCATOR_MIMALLOC)
    mi_free(ptr);
#else
    detail::aligned_free(ptr);
#endif
}

void engine_purge_memory() noexcept {
#if defined(ENGINE_ALLOCATOR_MIMALLOC)
    mi_collect(true);
#endif
}

} // namespace engine::core
