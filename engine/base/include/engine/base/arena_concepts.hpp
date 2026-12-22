#pragma once

#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

#include <algorithm>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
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

[[nodiscard]] constexpr bool is_power_of_two(usize value) noexcept {
    return std::has_single_bit(value);
}

inline void asan_poison_region(const void* addr, usize size) noexcept {
#if defined(ENGINE_CORE_HAS_ASAN)
    if (addr != nullptr && size > 0) {
        __asan_poison_memory_region(addr, size);
    }
#else
    (void)addr;
    (void)size;
#endif
}

inline void asan_unpoison_region(const void* addr, usize size) noexcept {
#if defined(ENGINE_CORE_HAS_ASAN)
    if (addr != nullptr && size > 0) {
        __asan_unpoison_memory_region(addr, size);
    }
#else
    (void)addr;
    (void)size;
#endif
}

[[nodiscard]] inline bool asan_address_is_poisoned(const void* addr) noexcept {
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

namespace detail {

[[nodiscard]] inline byte* aligned_block(byte* base, usize capacity, usize offset, usize size,
                                         usize alignment) noexcept {
    if (!base || !is_power_of_two(alignment)) return nullptr;
    void* ptr = base + offset;
    usize space = capacity - offset;
    return static_cast<byte*>(std::align(alignment, size, ptr, space));
}

[[nodiscard]] inline bool contains(const byte* base, usize capacity, const void* ptr) noexcept {
    if (!base || !ptr) return false;
    const uptr begin = reinterpret_cast<uptr>(base);
    const uptr addr = reinterpret_cast<uptr>(ptr);
    return addr >= begin && addr - begin < capacity;
}

template <class T> [[nodiscard]] constexpr bool mul_overflow(usize count, usize& bytes) noexcept {
    if (count > std::numeric_limits<usize>::max() / sizeof(T)) return true;
    bytes = count * sizeof(T);
    return false;
}

template <class Arena>
[[nodiscard]] void* calloc_bytes(Arena& arena, usize count, usize elem_size, usize alignment) noexcept {
    if (elem_size != 0 && count > std::numeric_limits<usize>::max() / elem_size) return nullptr;
    return arena.alloc_bytes(count * elem_size, alignment);
}

template <class T, class Arena>
    requires std::is_trivially_destructible_v<T>
[[nodiscard]] T* alloc_typed(Arena& arena, usize count, bool zero) noexcept {
    usize bytes = 0;
    if (count == 0 || mul_overflow<T>(count, bytes)) return nullptr;
    void* raw = zero ? arena.alloc_bytes(bytes, alignof(T)) : arena.alloc_bytes_no_zero(bytes, alignof(T));
    return static_cast<T*>(raw);
}

template <class T, class Arena>
    requires std::is_trivially_destructible_v<T>
[[nodiscard]] MutSpan<T> alloc_span_typed(Arena& arena, usize count, bool zero) noexcept {
    if (count == 0) return {};
    T* ptr = alloc_typed<T>(arena, count, zero);
    return ptr ? MutSpan<T>{ptr, count} : MutSpan<T>{};
}

template <class T, class Arena>
    requires std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>
[[nodiscard]] T* realloc_typed(Arena& arena, T* ptr, usize old_count, usize new_count, bool zero_tail) noexcept {
    usize old_bytes = 0;
    usize new_bytes = 0;
    if (mul_overflow<T>(old_count, old_bytes) || mul_overflow<T>(new_count, new_bytes)) return nullptr;
    void* raw = zero_tail ? arena.realloc_bytes(ptr, old_bytes, new_bytes, alignof(T))
                          : arena.realloc_bytes_no_zero(ptr, old_bytes, new_bytes, alignof(T));
    return static_cast<T*>(raw);
}

template <class T, class Arena, class... Args>
    requires std::is_trivially_destructible_v<T> && std::constructible_from<T, Args...>
[[nodiscard]] T* make_in(Arena& arena, Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
    void* raw = arena.alloc_bytes_no_zero(sizeof(T), alignof(T));
    if (!raw) return nullptr;
    return std::construct_at(static_cast<T*>(raw), std::forward<Args>(args)...);
}

template <class T, class Arena>
    requires std::is_trivially_copyable_v<std::remove_const_t<T>> &&
             std::is_trivially_destructible_v<std::remove_const_t<T>>
[[nodiscard]] MutSpan<std::remove_const_t<T>> clone_span(Arena& arena, std::span<T> src) noexcept {
    using U = std::remove_const_t<T>;
    if (src.empty()) return {};
    U* dst = alloc_typed<U>(arena, src.size(), false);
    if (!dst) return {};
    std::memcpy(dst, src.data(), src.size_bytes());
    return MutSpan<U>{dst, src.size()};
}

// Copies UTF-8 bytes with a trailing NUL so the result is a zero-copy ZStrView.
template <class Arena> [[nodiscard]] ZStrView dup_string_into(Arena& arena, StrView text) noexcept {
    if (text.size() == std::numeric_limits<usize>::max()) return {};
    c8* dst = alloc_typed<c8>(arena, text.size() + 1, false);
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

    [[nodiscard]] ArenaMark mark() const noexcept { return {used, this, generation}; }

    void advance(usize end, void* alloc_ptr) noexcept {
        used = end;
        peak = std::max(peak, used);
        last_alloc = alloc_ptr;
    }

    void rewind(byte* base, ArenaMark saved) noexcept {
        if (saved.owner != this || saved.generation != generation || saved.offset >= used) return;
        asan_poison_region(base + saved.offset, used - saved.offset);
        used = saved.offset;
        last_alloc = nullptr;
    }

    void reset(byte* base) noexcept {
        asan_poison_region(base, used);
        used = 0;
        last_alloc = nullptr;
        ++generation;
    }

    void take(ArenaCursor& source) noexcept {
        used = std::exchange(source.used, 0);
        peak = std::exchange(source.peak, 0);
        last_alloc = std::exchange(source.last_alloc, nullptr);
        ++generation;
        ++source.generation;
    }

    bool free_last(byte* base, const void* ptr) noexcept {
        if (ptr == nullptr || ptr != last_alloc || base == nullptr) return false;
        const uptr begin = reinterpret_cast<uptr>(base);
        const uptr addr = reinterpret_cast<uptr>(ptr);
        if (addr < begin) return false;
        const auto ptr_off = static_cast<usize>(addr - begin);
        if (ptr_off > used) return false;
        asan_poison_region(base + ptr_off, used - ptr_off);
        used = ptr_off;
        last_alloc = nullptr;
        return true;
    }
};

[[nodiscard]] inline bool is_last_alloc_tail(const ArenaCursor& cursor, const byte* base, const void* ptr,
                                             usize old_size, usize alignment, usize& out_offset) noexcept {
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

} // namespace detail

// Minimal zero-vtable arena contract shared by BasicArena compositions and ArenaRef.
template <class T>
concept IArena = requires(T& arena, const T& const_arena, void* mut_ptr, usize size, usize old_size, usize new_size,
                          usize alignment, ArenaMark saved, const void* ptr) {
    { arena.alloc_bytes(size, alignment) } noexcept -> std::same_as<void*>;
    { arena.alloc_bytes_no_zero(size, alignment) } noexcept -> std::same_as<void*>;
    { arena.realloc_bytes(mut_ptr, old_size, new_size, alignment) } noexcept -> std::same_as<void*>;
    { arena.realloc_bytes_no_zero(mut_ptr, old_size, new_size, alignment) } noexcept -> std::same_as<void*>;
    { arena.free_last(ptr) } noexcept -> std::same_as<bool>;
    { const_arena.mark() } noexcept -> std::same_as<ArenaMark>;
    { arena.rewind(saved) } noexcept -> std::same_as<void>;
    { const_arena.owns(ptr) } noexcept -> std::same_as<bool>;
};

// Storage policy contract for BasicArena<Storage>.
template <class S>
concept IArenaStorage = requires(S& storage, const S& const_storage, usize end, bool decommit) {
    { S::kDefaultDecommit } -> std::convertible_to<bool>;
    { storage.data() } noexcept -> std::same_as<byte*>;
    { const_storage.data() } noexcept -> std::same_as<const byte*>;
    { const_storage.capacity() } noexcept -> std::same_as<usize>;
    { storage.ensure_committed(end) } noexcept -> std::same_as<bool>;
    { storage.on_reset(decommit) } noexcept -> std::same_as<void>;
};

} // namespace core
