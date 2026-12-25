#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <bit>
#include <concepts>
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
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

namespace core {

inline constexpr usize kDefaultAlign = alignof(std::max_align_t);
inline constexpr usize kDefaultVirtualReserve =
    sizeof(void*) == 4 ? (usize{32} * 1024 * 1024) : (usize{256} * 1024 * 1024);

enum class MemTag : u8 {
    General = 0,
    Strings,
    Scratch,
    Frame,
    Area,
    Pool,
    Jobs,
};

[[nodiscard]] constexpr bool IsPowerOfTwo(usize value) noexcept {
    return std::has_single_bit(value);
}

inline void AsanPoisonRegion(const void* addr, usize size) noexcept {
#if defined(ENGINE_CORE_HAS_ASAN)
    if (addr != nullptr && size > 0) {
        __asan_poison_memory_region(addr, size);
    }
#else
    (void)addr;
    (void)size;
#endif
}

inline void AsanUnpoisonRegion(const void* addr, usize size) noexcept {
#if defined(ENGINE_CORE_HAS_ASAN)
    if (addr != nullptr && size > 0) {
        __asan_unpoison_memory_region(addr, size);
    }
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

// Marks are valid only for the instance that issued them, until reset or move.
struct ArenaMark {
    usize offset = 0;
    const void* owner = nullptr;
    u64 generation = 0;
};

} // namespace core

namespace core::detail {

[[nodiscard]] inline byte* AlignedBlock(byte* base, usize capacity, usize offset, usize size,
                                        usize alignment) noexcept {
    if (!base || !IsPowerOfTwo(alignment)) return nullptr;
    void* ptr = base + offset;
    usize space = capacity - offset;
    return static_cast<byte*>(std::align(alignment, size, ptr, space));
}

[[nodiscard]] inline bool Contains(const byte* base, usize capacity, const void* ptr) noexcept {
    if (!base || !ptr) return false;
    const uptr begin = reinterpret_cast<uptr>(base);
    const uptr addr = reinterpret_cast<uptr>(ptr);
    return addr >= begin && addr - begin < capacity;
}

template <class T> [[nodiscard]] constexpr bool MulOverflow(usize count, usize& bytes) noexcept {
    if (count > std::numeric_limits<usize>::max() / sizeof(T)) return true;
    bytes = count * sizeof(T);
    return false;
}

template <class Arena>
[[nodiscard]] void* CallocBytes(Arena& arena, usize count, usize elem_size, usize alignment) noexcept {
    if (elem_size != 0 && count > std::numeric_limits<usize>::max() / elem_size) return nullptr;
    return arena.AllocBytes(count * elem_size, alignment);
}

template <class T, class Arena>
    requires std::is_trivially_destructible_v<T>
[[nodiscard]] T* AllocTyped(Arena& arena, usize count, bool zero) noexcept {
    usize bytes = 0;
    if (count == 0 || MulOverflow<T>(count, bytes)) return nullptr;
    void* raw = zero ? arena.AllocBytes(bytes, alignof(T)) : arena.AllocBytesNoZero(bytes, alignof(T));
    return static_cast<T*>(raw);
}

template <class T, class Arena>
    requires std::is_trivially_destructible_v<T>
[[nodiscard]] MutSpan<T> AllocSpanTyped(Arena& arena, usize count, bool zero) noexcept {
    if (count == 0) return {};
    T* ptr = AllocTyped<T>(arena, count, zero);
    return ptr ? MutSpan<T>{ptr, count} : MutSpan<T>{};
}

template <class T, class Arena>
    requires std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>
[[nodiscard]] T* ReallocTyped(Arena& arena, T* ptr, usize old_count, usize new_count, bool zero_tail) noexcept {
    usize old_bytes = 0;
    usize new_bytes = 0;
    if (MulOverflow<T>(old_count, old_bytes) || MulOverflow<T>(new_count, new_bytes)) return nullptr;
    void* raw = zero_tail ? arena.ReallocBytes(ptr, old_bytes, new_bytes, alignof(T))
                          : arena.ReallocBytesNoZero(ptr, old_bytes, new_bytes, alignof(T));
    return static_cast<T*>(raw);
}

template <class T, class Arena, class... Args>
    requires std::is_trivially_destructible_v<T> && std::constructible_from<T, Args...>
[[nodiscard]] T* MakeIn(Arena& arena, Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
    void* raw = arena.AllocBytesNoZero(sizeof(T), alignof(T));
    if (!raw) return nullptr;
    return std::construct_at(static_cast<T*>(raw), std::forward<Args>(args)...);
}

template <class T, class Arena>
    requires std::is_trivially_copyable_v<std::remove_const_t<T>> &&
             std::is_trivially_destructible_v<std::remove_const_t<T>>
[[nodiscard]] MutSpan<std::remove_const_t<T>> CloneSpan(Arena& arena, std::span<T> src) noexcept {
    using U = std::remove_const_t<T>;
    if (src.empty()) return {};
    U* dst = AllocTyped<U>(arena, src.size(), false);
    if (!dst) return {};
    std::memcpy(dst, src.data(), src.size_bytes());
    return MutSpan<U>{dst, src.size()};
}

// Copies UTF-8 bytes with a trailing NUL so the result is a zero-copy ZStrView.
template <class Arena> [[nodiscard]] ZStrView DupStringInto(Arena& arena, StrView text) noexcept {
    if (text.size() == std::numeric_limits<usize>::max()) return {};
    c8* dst = AllocTyped<c8>(arena, text.size() + 1, false);
    if (!dst) return {};
    if (!text.empty()) std::memcpy(dst, text.data(), text.size());
    dst[text.size()] = '\0';
    return ZStrView{dst, text.size()};
}

struct ArenaCursor {
    usize used{};
    usize peak{};
    u64 generation{};
    void* last_alloc = nullptr;

    [[nodiscard]] ArenaMark Mark() const noexcept { return {used, this, generation}; }

    void Advance(usize end, void* alloc_ptr) noexcept {
        used = end;
        peak = std::max(peak, used);
        last_alloc = alloc_ptr;
    }

    void Rewind(byte* base, ArenaMark saved) noexcept {
        if (saved.owner != this || saved.generation != generation || saved.offset >= used) return;
        AsanPoisonRegion(base + saved.offset, used - saved.offset);
        used = saved.offset;
        last_alloc = nullptr;
    }

    void Reset(byte* base) noexcept {
        AsanPoisonRegion(base, used);
        used = 0;
        last_alloc = nullptr;
        ++generation;
    }

    void Take(ArenaCursor& source) noexcept {
        used = std::exchange(source.used, 0);
        peak = std::exchange(source.peak, 0);
        last_alloc = std::exchange(source.last_alloc, nullptr);
        ++generation;
        ++source.generation;
    }

    bool FreeLast(byte* base, const void* ptr) noexcept {
        if (ptr == nullptr || ptr != last_alloc || base == nullptr) return false;
        const uptr begin = reinterpret_cast<uptr>(base);
        const uptr addr = reinterpret_cast<uptr>(ptr);
        if (addr < begin) return false;
        const auto ptr_off = static_cast<usize>(addr - begin);
        if (ptr_off > used) return false;
        AsanPoisonRegion(base + ptr_off, used - ptr_off);
        used = ptr_off;
        last_alloc = nullptr;
        return true;
    }
};

[[nodiscard]] inline bool IsLastAllocTail(const ArenaCursor& cursor, const byte* base, const void* ptr, usize old_size,
                                          usize alignment, usize& out_offset) noexcept {
    if (ptr != cursor.last_alloc || base == nullptr) return false;
    const uptr begin = reinterpret_cast<uptr>(base);
    const uptr addr = reinterpret_cast<uptr>(ptr);
    if ((addr & (alignment - 1u)) != 0u || addr < begin) return false;
    const auto ptr_off = static_cast<usize>(addr - begin);
    if (ptr_off > cursor.used || old_size > cursor.used - ptr_off) return false;
    if (ptr_off + old_size != cursor.used) return false;
    out_offset = ptr_off;
    return true;
}

} // namespace core::detail

namespace core {

// Minimal zero-vtable arena contract shared by BasicArena compositions and ArenaRef.
template <class T>
concept IArena = requires(T& arena, const T& const_arena, void* mut_ptr, usize size, usize old_size, usize new_size,
                          usize alignment, ArenaMark saved, const void* ptr) {
    { arena.AllocBytes(size, alignment) } noexcept -> std::same_as<void*>;
    { arena.AllocBytesNoZero(size, alignment) } noexcept -> std::same_as<void*>;
    { arena.ReallocBytes(mut_ptr, old_size, new_size, alignment) } noexcept -> std::same_as<void*>;
    { arena.ReallocBytesNoZero(mut_ptr, old_size, new_size, alignment) } noexcept -> std::same_as<void*>;
    { arena.FreeLast(ptr) } noexcept -> std::same_as<bool>;
    { const_arena.Mark() } noexcept -> std::same_as<ArenaMark>;
    { arena.Rewind(saved) } noexcept -> std::same_as<void>;
    { const_arena.Owns(ptr) } noexcept -> std::same_as<bool>;
};

// Storage policy contract for BasicArena<StorageT>.
template <class S>
concept IArenaStorage = requires(S& storage, const S& const_storage, usize end, bool decommit) {
    { S::kDefaultDecommit } -> std::convertible_to<bool>;
    { storage.data() } noexcept -> std::same_as<byte*>;
    { const_storage.data() } noexcept -> std::same_as<const byte*>;
    { const_storage.capacity() } noexcept -> std::same_as<usize>;
    { storage.EnsureCommitted(end) } noexcept -> std::same_as<bool>;
    { storage.OnReset(decommit) } noexcept -> std::same_as<void>;
};

} // namespace core
