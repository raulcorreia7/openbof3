#pragma once

// Single concrete, non-templated Arena + 16-byte ArenaTemp + 2-slot TLS Scratch + FrameArena.

#include <engine/core/memory/heap_box.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <bit>
#include <concepts>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>

#if defined(__SANITIZE_ADDRESS__)
  #define ENGINE_CORE_HAS_ASAN 1
#elif defined(__has_feature)
  #if __has_feature(address_sanitizer)
    #define ENGINE_CORE_HAS_ASAN 1
  #endif
#endif

#if defined(ENGINE_CORE_HAS_ASAN)
  #include <sanitizer/asan_interface.h>
#endif

namespace core::memory {

#if defined(__EMSCRIPTEN__)
inline constexpr usize kDefaultVirtualReserve = usize{4} * kBytesPerMiB;
inline constexpr usize kDefaultVirtualCommitGranularity = usize{64} * kBytesPerKiB;
inline constexpr usize kDefaultAreaReserveBytes = usize{4} * kBytesPerMiB;
inline constexpr usize kDefaultScratchReserveBytes = usize{2} * kBytesPerMiB;
inline constexpr usize kDefaultFrameReservePerBuffer = usize{1} * kBytesPerMiB;
#elif INTPTR_MAX == INT32_MAX
inline constexpr usize kDefaultVirtualReserve = usize{16} * kBytesPerMiB;
inline constexpr usize kDefaultVirtualCommitGranularity = usize{32} * kBytesPerKiB;
inline constexpr usize kDefaultAreaReserveBytes = usize{8} * kBytesPerMiB;
inline constexpr usize kDefaultScratchReserveBytes = usize{8} * kBytesPerMiB;
inline constexpr usize kDefaultFrameReservePerBuffer = usize{4} * kBytesPerMiB;
#else
inline constexpr usize kDefaultVirtualReserve = usize{64} * kBytesPerMiB;
inline constexpr usize kDefaultVirtualCommitGranularity = usize{64} * kBytesPerKiB;
inline constexpr usize kDefaultAreaReserveBytes = usize{32} * kBytesPerMiB;
inline constexpr usize kDefaultScratchReserveBytes = usize{32} * kBytesPerMiB;
inline constexpr usize kDefaultFrameReservePerBuffer = usize{16} * kBytesPerMiB;
#endif
inline constexpr usize kDefaultScratchRetainBytes = usize{256} * kBytesPerKiB;

enum class MemTag : u8 {
    General = 0,
    Strings,
    Scratch,
    Frame,
    Area,
    Pool,
    Jobs,
};

using ArenaMark = usize;

[[nodiscard]] constexpr bool IsPowerOfTwo(usize value) noexcept {
    return std::has_single_bit(value);
}

inline void AsanPoisonRegion(const void* addr, usize size) noexcept {
#if defined(ENGINE_CORE_HAS_ASAN)
    if (addr != nullptr && size > 0u) __asan_poison_memory_region(addr, size);
#else
    (void)addr;
    (void)size;
#endif
}

inline void AsanUnpoisonRegion(const void* addr, usize size) noexcept {
#if defined(ENGINE_CORE_HAS_ASAN)
    if (addr != nullptr && size > 0u) __asan_unpoison_memory_region(addr, size);
#else
    (void)addr;
    (void)size;
#endif
}

[[nodiscard]] inline bool AsanAddressIsPoisoned(const void* addr) noexcept {
#if defined(ENGINE_CORE_HAS_ASAN)
    return addr != nullptr && __asan_address_is_poisoned(addr) != 0;
#else
    (void)addr;
    return false;
#endif
}

struct VirtualArenaConfig {
    usize reserve_bytes = kDefaultVirtualReserve;
    usize commit_granularity = kDefaultVirtualCommitGranularity;
    cstr debug_name = "arena";
    MemTag tag = MemTag::General;
};

// Concrete linear arena backed by OS virtual memory (reserve + demand commit) or a caller buffer.
class Arena {
public:
    explicit Arena(usize reserve_bytes = kDefaultVirtualReserve,
                   usize commit_granularity = kDefaultVirtualCommitGranularity, cstr debug_name = "arena",
                   MemTag tag = MemTag::General) noexcept;
    explicit Arena(VirtualArenaConfig config) noexcept
        : Arena(config.reserve_bytes, config.commit_granularity, config.debug_name, config.tag) {}
    explicit Arena(MutByteSpan buffer) noexcept;
    Arena(byte* base, usize capacity) noexcept : Arena(MutByteSpan{base, capacity}) {}
    ~Arena() noexcept { Release(); }

    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;
    Arena(Arena&& other) noexcept;
    Arena& operator=(Arena&& other) noexcept;

    [[nodiscard]] inline void* AllocBytesNoZero(usize size, usize alignment = kDefaultAlign) noexcept {
        if (m_base != nullptr && IsPowerOfTwo(alignment)) [[likely]] {
            const uptr base_addr = reinterpret_cast<uptr>(m_base);
            const uptr cur_addr = base_addr + m_pos;
            const uptr mask = alignment - 1u;
            const uptr aligned_addr = (cur_addr + mask) & ~mask;
            const usize aligned_off = static_cast<usize>(aligned_addr - base_addr);
            if (aligned_addr >= cur_addr && size <= m_committed && aligned_off <= m_committed - size) [[likely]] {
                byte* const ptr = m_base + aligned_off;
                AsanUnpoisonRegion(ptr, size);
                m_pos = aligned_off + size;
                if (m_pos > m_peak) m_peak = m_pos;
                m_last_alloc = ptr;
                return ptr;
            }
        }
        return AllocBytesNoZeroSlow(size, alignment);
    }

    [[nodiscard]] inline void* AllocBytes(usize size, usize alignment = kDefaultAlign) noexcept {
        void* const ptr = AllocBytesNoZero(size, alignment);
        if (ptr != nullptr && size > 0u) std::memset(ptr, 0, size);
        return ptr;
    }

    [[nodiscard]] void* Calloc(usize count, usize elem_size, usize alignment = kDefaultAlign) noexcept;
    [[nodiscard]] void* ReallocBytesNoZero(void* ptr, usize old_size, usize new_size,
                                           usize alignment = kDefaultAlign) noexcept;
    [[nodiscard]] void* ReallocBytes(void* ptr, usize old_size, usize new_size,
                                     usize alignment = kDefaultAlign) noexcept;

    inline bool FreeLast(const void* ptr) noexcept {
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

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* Push(usize count = 1u) noexcept {
        return AllocTyped<T>(count, true);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* Alloc(usize count = 1u) noexcept {
        return Push<T>(count);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* PushNoZero(usize count = 1u) noexcept {
        return AllocTyped<T>(count, false);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* AllocNoZero(usize count = 1u) noexcept {
        return PushNoZero<T>(count);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] MutSpan<T> PushSpan(usize count) noexcept {
        if (count == 0u) return {};
        T* ptr = Push<T>(count);
        return ptr ? MutSpan<T>{ptr, count} : MutSpan<T>{};
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] MutSpan<T> AllocSpan(usize count) noexcept {
        return PushSpan<T>(count);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] MutSpan<T> AllocSpanNoZero(usize count) noexcept {
        if (count == 0u) return {};
        T* ptr = PushNoZero<T>(count);
        return ptr ? MutSpan<T>{ptr, count} : MutSpan<T>{};
    }

    template <class T>
        requires std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>
    [[nodiscard]] T* Realloc(T* ptr, usize old_count, usize new_count) noexcept {
        return ReallocTyped<T>(ptr, old_count, new_count, true);
    }

    template <class T>
        requires std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>
    [[nodiscard]] T* ReallocNoZero(T* ptr, usize old_count, usize new_count) noexcept {
        return ReallocTyped<T>(ptr, old_count, new_count, false);
    }

    template <class T, class... Args>
        requires std::is_trivially_destructible_v<T> && std::constructible_from<T, Args...>
    [[nodiscard]] T* Make(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
        void* raw = AllocBytesNoZero(sizeof(T), alignof(T));
        return raw ? std::construct_at(static_cast<T*>(raw), std::forward<Args>(args)...) : nullptr;
    }

    template <class T>
        requires std::is_trivially_copyable_v<std::remove_const_t<T>> &&
                 std::is_trivially_destructible_v<std::remove_const_t<T>>
    [[nodiscard]] MutSpan<std::remove_const_t<T>> Clone(std::span<T> src) noexcept {
        using U = std::remove_const_t<T>;
        if (src.empty()) return {};
        U* dst = PushNoZero<U>(src.size());
        if (!dst) return {};
        std::memcpy(dst, src.data(), src.size_bytes());
        return MutSpan<U>{dst, src.size()};
    }

    template <class T>
        requires std::is_trivially_copyable_v<std::remove_const_t<T>> &&
                 std::is_trivially_destructible_v<std::remove_const_t<T>>
    [[nodiscard]] MutSpan<std::remove_const_t<T>> CopySpan(std::span<T> src) noexcept {
        return Clone(src);
    }

    [[nodiscard]] ZStrView DupString(StrView text) noexcept;
    [[nodiscard]] ZStrView AllocString(StrView text) noexcept { return DupString(text); }
    [[nodiscard]] ZStrView Format(cstr fmt, ...) noexcept;

    [[nodiscard]] usize Pos() const noexcept { return m_pos; }
    [[nodiscard]] usize Used() const noexcept { return m_pos; }
    [[nodiscard]] usize size() const noexcept { return m_pos; }
    [[nodiscard]] bool empty() const noexcept { return m_pos == 0u; }
    [[nodiscard]] ArenaMark Mark() const noexcept { return m_pos; }

    inline void PopTo(usize pos) noexcept {
        if (pos >= m_pos || m_base == nullptr) return;
        AsanPoisonRegion(m_base + pos, m_pos - pos);
        m_pos = pos;
        m_last_alloc = nullptr;
        if (m_pos == 0u && m_auto_trim_retain > 0u && m_committed > m_auto_trim_retain) [[unlikely]] {
            Trim(m_auto_trim_retain);
        }
    }
    void Rewind(ArenaMark saved) noexcept { PopTo(saved); }
    void Trim(usize retain_bytes = 0u) noexcept;
    void SetAutoTrimRetain(usize retain_bytes) noexcept { m_auto_trim_retain = retain_bytes; }
    void Reset(bool decommit_excess = false) noexcept;
    void clear() noexcept { Reset(false); }

    [[nodiscard]] usize Committed() const noexcept { return m_committed; }
    [[nodiscard]] usize Reserved() const noexcept { return m_reserved; }
    [[nodiscard]] usize capacity() const noexcept { return m_reserved; }
    [[nodiscard]] usize MaxSize() const noexcept { return m_reserved; }
    [[nodiscard]] usize Remaining() const noexcept { return m_reserved - m_pos; }
    [[nodiscard]] usize HighWater() const noexcept { return m_peak; }
    [[nodiscard]] bool Owns(const void* ptr) const noexcept;
    [[nodiscard]] cstr DebugName() const noexcept { return m_debug_name; }
    [[nodiscard]] MemTag Tag() const noexcept { return m_tag; }

private:
    template <class T> [[nodiscard]] T* AllocTyped(usize count, bool zero) noexcept {
        if (count == 0u || count > std::numeric_limits<usize>::max() / sizeof(T)) return nullptr;
        const usize bytes = count * sizeof(T);
        void* raw = zero ? AllocBytes(bytes, alignof(T)) : AllocBytesNoZero(bytes, alignof(T));
        return static_cast<T*>(raw);
    }

    template <class T> [[nodiscard]] T* ReallocTyped(T* ptr, usize old_count, usize new_count, bool zero) noexcept {
        if (old_count > std::numeric_limits<usize>::max() / sizeof(T) ||
            new_count > std::numeric_limits<usize>::max() / sizeof(T)) {
            return nullptr;
        }
        const usize old_bytes = old_count * sizeof(T);
        const usize new_bytes = new_count * sizeof(T);
        void* raw = zero ? ReallocBytes(ptr, old_bytes, new_bytes, alignof(T))
                         : ReallocBytesNoZero(ptr, old_bytes, new_bytes, alignof(T));
        return static_cast<T*>(raw);
    }

    [[nodiscard]] void* AllocBytesNoZeroSlow(usize size, usize alignment) noexcept;
    [[nodiscard]] bool CommitTo(usize end) noexcept;
    [[nodiscard]] void* ReallocInPlace(void* ptr, usize ptr_off, usize old_size, usize new_size,
                                       bool zero_tail) noexcept;
    [[nodiscard]] void* ReallocBytesImpl(void* ptr, usize old_size, usize new_size, usize alignment,
                                         bool zero_tail) noexcept;
    void Release() noexcept;

    byte* m_base = nullptr;
    usize m_reserved = 0u;
    usize m_committed = 0u;
    usize m_pos = 0u;
    usize m_peak = 0u;
    usize m_commit_granularity = kDefaultVirtualCommitGranularity;
    usize m_auto_trim_retain = 0u;
    void* m_last_alloc = nullptr;
    cstr m_debug_name = "arena";
    MemTag m_tag = MemTag::General;
    bool m_owns_vm = false;
};

using VirtualArena = Arena;
using AreaArena = Arena;
using LinearArena = Arena;

class [[nodiscard]] ArenaTemp {
public:
    using ArenaType = core::memory::Arena;

    explicit ArenaTemp(ArenaType& arena) noexcept : m_arena(&arena), m_pos(arena.Pos()) {}
    ~ArenaTemp() noexcept {
        if (m_arena != nullptr) m_arena->PopTo(m_pos);
    }

    ArenaTemp(const ArenaTemp&) = delete;
    ArenaTemp& operator=(const ArenaTemp&) = delete;
    ArenaTemp(ArenaTemp&& other) noexcept : m_arena(std::exchange(other.m_arena, nullptr)), m_pos(other.m_pos) {}
    ArenaTemp& operator=(ArenaTemp&& other) noexcept {
        if (this == &other) return *this;
        if (m_arena != nullptr) m_arena->PopTo(m_pos);
        m_arena = std::exchange(other.m_arena, nullptr);
        m_pos = other.m_pos;
        return *this;
    }

    [[nodiscard]] ArenaType& Arena() noexcept { return *m_arena; }
    [[nodiscard]] usize Pos() const noexcept { return m_pos; }

private:
    ArenaType* m_arena = nullptr;
    usize m_pos = 0u;
};

static_assert(sizeof(ArenaTemp) == 2u * sizeof(void*));

using ArenaScope = ArenaTemp;
using ScratchGuard = ArenaTemp;

// Two-slot TLS scratch (Ryan Fleury pattern): picks slot 0 unless in conflicts, else slot 1.
[[nodiscard]] ArenaTemp Scratch(Span<const Arena* const> conflicts = {}) noexcept;
[[nodiscard]] inline ArenaTemp AcquireScratch(Span<const Arena* const> conflicts = {}) noexcept {
    return Scratch(conflicts);
}

// Ping-pong frame allocator: swapping retains the previous frame until the next swap.
class FrameArena {
public:
    static constexpr usize kDefaultReservePerBuffer = kDefaultFrameReservePerBuffer;
    static constexpr usize kDefaultCommitGranularity = kDefaultVirtualCommitGranularity;

    explicit FrameArena(usize reserve_per_buffer = kDefaultReservePerBuffer,
                        usize commit_granularity = kDefaultCommitGranularity) noexcept;

    FrameArena(const FrameArena&) = delete;
    FrameArena& operator=(const FrameArena&) = delete;

    [[nodiscard]] Arena& Current() noexcept { return m_buffers[m_active]; }
    [[nodiscard]] const Arena& Current() const noexcept { return m_buffers[m_active]; }
    [[nodiscard]] Arena& Previous() noexcept { return m_buffers[1u - m_active]; }
    [[nodiscard]] const Arena& Previous() const noexcept { return m_buffers[1u - m_active]; }

    void swap(bool decommit_excess = false) noexcept;

    [[nodiscard]] u64 FrameIndex() const noexcept { return m_frame_index; }

private:
    std::array<Arena, 2> m_buffers;
    usize m_active = 0u;
    u64 m_frame_index = 0u;
};

void PurgeHeapMemory() noexcept;

} // namespace core::memory

namespace core {

using memory::AcquireScratch;
using memory::AreaArena;
using memory::Arena;
using memory::ArenaMark;
using memory::ArenaScope;
using memory::ArenaTemp;
using memory::AsanAddressIsPoisoned;
using memory::AsanPoisonRegion;
using memory::AsanUnpoisonRegion;
using memory::FrameArena;
using memory::IsPowerOfTwo;
using memory::kDefaultAreaReserveBytes;
using memory::kDefaultScratchRetainBytes;
using memory::kDefaultVirtualCommitGranularity;
using memory::kDefaultVirtualReserve;
using memory::LinearArena;
using memory::MemTag;
using memory::PurgeHeapMemory;
using memory::Scratch;
using memory::ScratchGuard;
using memory::VirtualArena;
using memory::VirtualArenaConfig;

} // namespace core
