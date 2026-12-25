#include <engine/core/checked.hpp>
#include <engine/core/memory/arena.hpp>

#include "arena_vm.hpp"

#include <algorithm>
#include <forward_list>
#include <utility>

#if defined(ENGINE_ALLOCATOR_MIMALLOC)
  #include <mimalloc.h>
#endif

namespace core {

VirtualStorage::VirtualStorage(VirtualArenaConfig config) noexcept
    : m_debug_name(config.debug_name ? config.debug_name : "arena"), m_tag(config.tag) {
    const usize page = detail::VmPageSize();
    const usize gran = std::max(config.commit_granularity, page);
    m_commit_granularity = core::CheckedAlignUp(gran, page).value_or(0);
    if (m_commit_granularity == 0) m_commit_granularity = page;

    const usize requested = config.reserve_bytes > 0 ? config.reserve_bytes : m_commit_granularity;
    const usize aligned_reserve = core::CheckedAlignUp(requested, m_commit_granularity).value_or(0);
    if (aligned_reserve == 0) return;

    void* mem = detail::VmReserve(aligned_reserve);
    if (mem == nullptr) return;

    m_base = static_cast<byte*>(mem);
    m_reserved = aligned_reserve;
}

void VirtualStorage::Release() noexcept {
    if (!m_base) return;
    AsanUnpoisonRegion(m_base, m_committed);
    detail::VmRelease(m_base, m_reserved);
    m_base = nullptr;
    m_reserved = 0;
    m_committed = 0;
}

VirtualStorage::VirtualStorage(VirtualStorage&& other) noexcept
    : m_base(std::exchange(other.m_base, nullptr)), m_reserved(std::exchange(other.m_reserved, 0)),
      m_committed(std::exchange(other.m_committed, 0)), m_commit_granularity(other.m_commit_granularity),
      m_debug_name(other.m_debug_name), m_tag(other.m_tag) {}

VirtualStorage& VirtualStorage::operator=(VirtualStorage&& other) noexcept {
    if (this == &other) return *this;
    Release();
    m_base = std::exchange(other.m_base, nullptr);
    m_reserved = std::exchange(other.m_reserved, 0);
    m_committed = std::exchange(other.m_committed, 0);
    m_commit_granularity = other.m_commit_granularity;
    m_debug_name = other.m_debug_name;
    m_tag = other.m_tag;
    return *this;
}

bool VirtualStorage::CommitTo(usize end) noexcept {
    const usize next = core::CheckedAlignUp(end, m_commit_granularity).value_or(m_reserved);
    const usize bytes = std::min(next, m_reserved) - m_committed;
    if (!detail::VmCommit(m_base + m_committed, bytes)) return false;
    AsanPoisonRegion(m_base + m_committed, bytes);
    m_committed += bytes;
    return true;
}

void VirtualStorage::OnReset(bool decommit_excess) noexcept {
    if (decommit_excess && m_base != nullptr && m_committed > 0) {
        if (detail::VmDecommit(m_base, m_committed)) {
            AsanUnpoisonRegion(m_base, m_committed);
            m_committed = 0;
        } else {
            AsanPoisonRegion(m_base, m_committed);
        }
    }
}

ScratchGuard AcquireScratch(Span<const VirtualArena*> conflicts) {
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
    : m_buffers{
          VirtualArena{VirtualArenaConfig{reserve_per_buffer, commit_granularity, "frame_a", MemTag::Frame}},
          VirtualArena{VirtualArenaConfig{reserve_per_buffer, commit_granularity, "frame_b", MemTag::Frame}},
      } {}

void FrameArena::swap(bool decommit_excess) noexcept {
    m_active = 1 - m_active;
    ++m_frame_index;
    m_buffers[m_active].Reset(decommit_excess);
}

void* HeapAlloc(usize size, usize align) noexcept {
    if (!IsPowerOfTwo(align)) return nullptr;
    const usize eff_align = std::max(align, alignof(void*));
    const usize req_size = size == 0 ? eff_align : size;
#if defined(ENGINE_ALLOCATOR_MIMALLOC)
    return mi_malloc_aligned(req_size, eff_align);
#else
    return detail::AlignedAllocate(req_size, eff_align);
#endif
}

void HeapFree(void* ptr) noexcept {
#if defined(ENGINE_ALLOCATOR_MIMALLOC)
    mi_free(ptr);
#else
    detail::AlignedFree(ptr);
#endif
}

void PurgeHeapMemory() noexcept {
#if defined(ENGINE_ALLOCATOR_MIMALLOC)
    mi_collect(true);
#endif
}

} // namespace core
