#include <engine/core/checked.hpp>
#include <engine/core/memory/arena.hpp>

#include "arena_vm.hpp"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <utility>

#if defined(ENGINE_ALLOCATOR_MIMALLOC)
  #include <mimalloc.h>
#endif

namespace core::memory {

namespace {

[[nodiscard]] bool IsLastAllocTail(const byte* base, usize pos, const void* last_alloc, const void* ptr, usize old_size,
                                   usize alignment, usize& out_offset) noexcept {
    if (ptr != last_alloc || base == nullptr) return false;
    const uptr begin = reinterpret_cast<uptr>(base);
    const uptr addr = reinterpret_cast<uptr>(ptr);
    if ((addr & (alignment - 1u)) != 0u || addr < begin) return false;
    const auto ptr_off = static_cast<usize>(addr - begin);
    if (ptr_off > pos || old_size > pos - ptr_off || ptr_off + old_size != pos) return false;
    out_offset = ptr_off;
    return true;
}

} // namespace

Arena::Arena(usize reserve_bytes, usize commit_granularity, cstr debug_name, MemTag tag) noexcept
    : m_debug_name(debug_name ? debug_name : "arena"), m_tag(tag), m_owns_vm(true) {
    const usize page = platform::memory::PageSize();
    const usize gran = std::max(commit_granularity, page);
    m_commit_granularity = core::CheckedAlignUp(gran, page).value_or(page);

    const usize requested = reserve_bytes > 0u ? reserve_bytes : m_commit_granularity;
    const usize aligned_reserve = core::CheckedAlignUp(requested, m_commit_granularity).value_or(0u);
    if (aligned_reserve == 0u) return;

    void* const mem = platform::memory::ReservePages(aligned_reserve);
    if (mem == nullptr) return;

    m_base = static_cast<byte*>(mem);
    m_reserved = aligned_reserve;
}

Arena::Arena(MutByteSpan buffer) noexcept
    : m_base(buffer.data()), m_reserved(buffer.size()), m_committed(buffer.size()), m_commit_granularity(0u),
      m_debug_name("buffer") {
    AsanPoisonRegion(m_base, m_reserved);
}

Arena::Arena(Arena&& other) noexcept
    : m_base(std::exchange(other.m_base, nullptr)), m_reserved(std::exchange(other.m_reserved, 0u)),
      m_committed(std::exchange(other.m_committed, 0u)), m_pos(std::exchange(other.m_pos, 0u)),
      m_peak(std::exchange(other.m_peak, 0u)), m_commit_granularity(other.m_commit_granularity),
      m_auto_trim_retain(std::exchange(other.m_auto_trim_retain, 0u)),
      m_last_alloc(std::exchange(other.m_last_alloc, nullptr)), m_debug_name(other.m_debug_name), m_tag(other.m_tag),
      m_owns_vm(std::exchange(other.m_owns_vm, false)) {}

Arena& Arena::operator=(Arena&& other) noexcept {
    if (this == &other) return *this;
    Release();
    m_base = std::exchange(other.m_base, nullptr);
    m_reserved = std::exchange(other.m_reserved, 0u);
    m_committed = std::exchange(other.m_committed, 0u);
    m_pos = std::exchange(other.m_pos, 0u);
    m_peak = std::exchange(other.m_peak, 0u);
    m_commit_granularity = other.m_commit_granularity;
    m_auto_trim_retain = std::exchange(other.m_auto_trim_retain, 0u);
    m_last_alloc = std::exchange(other.m_last_alloc, nullptr);
    m_debug_name = other.m_debug_name;
    m_tag = other.m_tag;
    m_owns_vm = std::exchange(other.m_owns_vm, false);
    return *this;
}

void Arena::Release() noexcept {
    if (m_base == nullptr) return;
    if (m_owns_vm) {
        AsanUnpoisonRegion(m_base, m_committed);
        platform::memory::ReleasePages(m_base, m_reserved);
    } else {
        AsanUnpoisonRegion(m_base, m_reserved);
    }
    m_base = nullptr;
    m_reserved = 0u;
    m_committed = 0u;
    m_pos = 0u;
    m_peak = 0u;
    m_last_alloc = nullptr;
    m_owns_vm = false;
}

bool Arena::CommitTo(usize end) noexcept {
    if (end <= m_committed) return true;
    if (!m_owns_vm || end > m_reserved) return false;
    const usize next = core::CheckedAlignUp(end, m_commit_granularity).value_or(m_reserved);
    const usize bytes = std::min(next, m_reserved) - m_committed;
    if (!platform::memory::CommitPages(m_base + m_committed, bytes)) return false;
    AsanPoisonRegion(m_base + m_committed, bytes);
    m_committed += bytes;
    return true;
}

void* Arena::AllocBytesNoZero(usize size, usize alignment) noexcept {
    if (m_base == nullptr || !IsPowerOfTwo(alignment)) return nullptr;
    void* ptr = m_base + m_pos;
    usize space = m_reserved - m_pos;
    auto* const aligned = static_cast<byte*>(std::align(alignment, size, ptr, space));
    if (aligned == nullptr) return nullptr;
    const usize end = static_cast<usize>(aligned - m_base) + size;
    if (!CommitTo(end)) return nullptr;
    AsanUnpoisonRegion(aligned, size);
    m_pos = end;
    m_peak = std::max(m_peak, m_pos);
    m_last_alloc = aligned;
    return aligned;
}

void* Arena::AllocBytes(usize size, usize alignment) noexcept {
    void* const ptr = AllocBytesNoZero(size, alignment);
    if (ptr != nullptr && size > 0u) std::memset(ptr, 0, size);
    return ptr;
}

void* Arena::Calloc(usize count, usize elem_size, usize alignment) noexcept {
    if (elem_size != 0u && count > std::numeric_limits<usize>::max() / elem_size) return nullptr;
    return AllocBytes(count * elem_size, alignment);
}

void* Arena::ReallocInPlace(void* ptr, usize ptr_off, usize old_size, usize new_size, bool zero_tail) noexcept {
    if (new_size <= old_size) {
        AsanPoisonRegion(m_base + ptr_off + new_size, old_size - new_size);
        m_pos = ptr_off + new_size;
        return ptr;
    }
    if (new_size > m_reserved - ptr_off) return nullptr;
    const usize new_end = ptr_off + new_size;
    if (!CommitTo(new_end)) return nullptr;
    byte* const tail = m_base + ptr_off + old_size;
    const usize grow = new_size - old_size;
    AsanUnpoisonRegion(tail, grow);
    if (zero_tail) std::memset(tail, 0, grow);
    m_pos = new_end;
    m_peak = std::max(m_peak, m_pos);
    return ptr;
}

void* Arena::ReallocBytesImpl(void* ptr, usize old_size, usize new_size, usize alignment, bool zero_tail) noexcept {
    if (!IsPowerOfTwo(alignment)) return nullptr;
    if (new_size == 0u) {
        (void)FreeLast(ptr);
        return nullptr;
    }
    if (ptr == nullptr) return zero_tail ? AllocBytes(new_size, alignment) : AllocBytesNoZero(new_size, alignment);

    usize ptr_off = 0u;
    if (IsLastAllocTail(m_base, m_pos, m_last_alloc, ptr, old_size, alignment, ptr_off)) {
        return ReallocInPlace(ptr, ptr_off, old_size, new_size, zero_tail);
    }

    if (new_size <= old_size && (reinterpret_cast<uptr>(ptr) & (alignment - 1u)) == 0u) return ptr;

    void* const fresh = AllocBytesNoZero(new_size, alignment);
    if (fresh == nullptr) return nullptr;
    const usize copy_bytes = std::min(old_size, new_size);
    if (copy_bytes > 0u) std::memcpy(fresh, ptr, copy_bytes);
    if (zero_tail && new_size > old_size) std::memset(static_cast<byte*>(fresh) + old_size, 0, new_size - old_size);
    return fresh;
}

void* Arena::ReallocBytesNoZero(void* ptr, usize old_size, usize new_size, usize alignment) noexcept {
    return ReallocBytesImpl(ptr, old_size, new_size, alignment, false);
}

void* Arena::ReallocBytes(void* ptr, usize old_size, usize new_size, usize alignment) noexcept {
    return ReallocBytesImpl(ptr, old_size, new_size, alignment, true);
}

bool Arena::FreeLast(const void* ptr) noexcept {
    if (ptr == nullptr || ptr != m_last_alloc || m_base == nullptr) return false;
    const uptr begin = reinterpret_cast<uptr>(m_base);
    const uptr addr = reinterpret_cast<uptr>(ptr);
    if (addr < begin) return false;
    const auto ptr_off = static_cast<usize>(addr - begin);
    if (ptr_off > m_pos) return false;
    AsanPoisonRegion(m_base + ptr_off, m_pos - ptr_off);
    m_pos = ptr_off;
    m_last_alloc = nullptr;
    return true;
}

ZStrView Arena::DupString(StrView text) noexcept {
    if (text.size() == std::numeric_limits<usize>::max()) return {};
    c8* const dst = PushNoZero<c8>(text.size() + 1u);
    if (dst == nullptr) return {};
    if (!text.empty()) std::memcpy(dst, text.data(), text.size());
    dst[text.size()] = '\0';
    return ZStrView{dst, text.size()};
}

ZStrView Arena::Format(cstr fmt, ...) noexcept {
    if (fmt == nullptr) return {};
    va_list args;
    va_start(args, fmt);
    va_list args_copy;
    va_copy(args_copy, args);
    const int needed = std::vsnprintf(nullptr, 0u, fmt, args);
    va_end(args);
    if (needed < 0) {
        va_end(args_copy);
        return {};
    }
    const auto len = static_cast<usize>(needed);
    c8* const dst = PushNoZero<c8>(len + 1u);
    if (dst == nullptr) {
        va_end(args_copy);
        return {};
    }
    const int written = std::vsnprintf(dst, len + 1u, fmt, args_copy);
    va_end(args_copy);
    if (written < 0) return {};
    dst[len] = '\0';
    return ZStrView{dst, len};
}

void Arena::PopTo(usize pos) noexcept {
    if (pos >= m_pos || m_base == nullptr) return;
    AsanPoisonRegion(m_base + pos, m_pos - pos);
    m_pos = pos;
    m_last_alloc = nullptr;
    if (m_pos == 0u && m_auto_trim_retain > 0u && m_committed > m_auto_trim_retain) {
        Trim(m_auto_trim_retain);
    }
}

void Arena::Trim(usize retain_bytes) noexcept {
    if (m_base == nullptr || !m_owns_vm || m_committed == 0u) return;
    const usize desired = std::max(m_pos, retain_bytes);
    const usize keep =
        desired == 0u
            ? 0u
            : std::min(core::CheckedAlignUp(desired, m_commit_granularity).value_or(m_committed), m_committed);
    if (keep >= m_committed) return;
    const usize release_bytes = m_committed - keep;
    if (platform::memory::DecommitPages(m_base + keep, release_bytes)) {
        AsanUnpoisonRegion(m_base + keep, release_bytes);
        m_committed = keep;
    }
}

void Arena::Reset(bool decommit_excess) noexcept {
    if (m_base == nullptr) return;
    AsanPoisonRegion(m_base, m_pos);
    m_pos = 0u;
    m_last_alloc = nullptr;
    if (decommit_excess && m_owns_vm && m_committed > 0u) {
        if (platform::memory::DecommitPages(m_base, m_committed)) {
            AsanUnpoisonRegion(m_base, m_committed);
            m_committed = 0u;
        } else {
            AsanPoisonRegion(m_base, m_committed);
        }
    }
}

bool Arena::Owns(const void* ptr) const noexcept {
    if (m_base == nullptr || ptr == nullptr) return false;
    const uptr begin = reinterpret_cast<uptr>(m_base);
    const uptr addr = reinterpret_cast<uptr>(ptr);
    return addr >= begin && addr - begin < m_reserved;
}

ArenaTemp Scratch(Span<const Arena* const> conflicts) noexcept {
    thread_local auto tls_scratch = []() noexcept {
        std::array<Arena, 2> slots{
            Arena{kDefaultScratchReserveBytes, kDefaultVirtualCommitGranularity, "scratch_0", MemTag::Scratch},
            Arena{kDefaultScratchReserveBytes, kDefaultVirtualCommitGranularity, "scratch_1", MemTag::Scratch},
        };
        slots[0].SetAutoTrimRetain(kDefaultScratchRetainBytes);
        slots[1].SetAutoTrimRetain(kDefaultScratchRetainBytes);
        return slots;
    }();
    const bool conflict0 = std::ranges::contains(conflicts, tls_scratch.data());
    return ArenaTemp{conflict0 ? tls_scratch[1] : tls_scratch[0]};
}

FrameArena::FrameArena(usize reserve_per_buffer, usize commit_granularity) noexcept
    : m_buffers{
          Arena{reserve_per_buffer, commit_granularity, "frame_a", MemTag::Frame},
          Arena{reserve_per_buffer, commit_granularity, "frame_b", MemTag::Frame},
      } {}

void FrameArena::swap(bool decommit_excess) noexcept {
    m_active = 1u - m_active;
    ++m_frame_index;
    m_buffers[m_active].Reset(decommit_excess);
}

void PurgeHeapMemory() noexcept {
#if defined(ENGINE_ALLOCATOR_MIMALLOC)
    mi_collect(true);
#endif
}

} // namespace core::memory

namespace core {

void* HeapAlloc(usize size, usize align) noexcept {
    if (!IsPowerOfTwo(align)) return nullptr;
    const usize eff_align = std::max(align, alignof(void*));
    const usize req_size = size == 0u ? eff_align : size;
#if defined(ENGINE_ALLOCATOR_MIMALLOC)
    return mi_malloc_aligned(req_size, eff_align);
#else
    return platform::memory::Alloc(req_size, eff_align);
#endif
}

void HeapFree(void* ptr) noexcept {
#if defined(ENGINE_ALLOCATOR_MIMALLOC)
    mi_free(ptr);
#else
    platform::memory::Free(ptr);
#endif
}

} // namespace core
