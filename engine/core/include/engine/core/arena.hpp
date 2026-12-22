#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <memory_resource>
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

namespace engine::core {

using namespace engine::types;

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
        const usize ptr_off = static_cast<usize>(addr - begin);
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
    const usize ptr_off = static_cast<usize>(addr - begin);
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

// Non-owning caller-provided buffer storage.
class BorrowedStorage {
public:
    static constexpr bool kDefaultDecommit = false;

    BorrowedStorage() noexcept = default;

    BorrowedStorage(byte* base, usize capacity) noexcept : base_(base), capacity_(capacity) {
        asan_poison_region(base_, capacity_);
    }

    explicit BorrowedStorage(MutByteSpan storage) noexcept : BorrowedStorage(storage.data(), storage.size()) {}

    ~BorrowedStorage() noexcept {
        if (base_ != nullptr && capacity_ > 0) {
            asan_unpoison_region(base_, capacity_);
        }
    }

    BorrowedStorage(const BorrowedStorage&) = delete;
    BorrowedStorage& operator=(const BorrowedStorage&) = delete;

    [[nodiscard]] byte* data() noexcept { return base_; }
    [[nodiscard]] const byte* data() const noexcept { return base_; }
    [[nodiscard]] usize capacity() const noexcept { return capacity_; }
    [[nodiscard]] bool ensure_committed(usize end) const noexcept { return end <= capacity_; }
    static void on_reset(bool) noexcept {}

private:
    byte* base_ = nullptr;
    usize capacity_ = 0;
};

// Fixed inline stack/member storage with compile-time capacity and alignment.
template <usize N, usize Align = kDefaultAlign> class InlineStorage {
public:
    static_assert(is_power_of_two(Align), "InlineStorage alignment must be a power of two");
    static constexpr bool kDefaultDecommit = false;

    InlineStorage() noexcept { asan_poison_region(buffer_.data(), N); }
    ~InlineStorage() noexcept { asan_unpoison_region(buffer_.data(), N); }

    InlineStorage(const InlineStorage&) = delete;
    InlineStorage& operator=(const InlineStorage&) = delete;

    [[nodiscard]] byte* data() noexcept { return buffer_.data(); }
    [[nodiscard]] const byte* data() const noexcept { return buffer_.data(); }
    [[nodiscard]] static constexpr usize capacity() noexcept { return N; }
    [[nodiscard]] static constexpr bool ensure_committed(usize end) noexcept { return end <= N; }
    static constexpr void on_reset(bool) noexcept {}

private:
    alignas(Align) std::array<byte, N> buffer_;
};

// Platform-backed growable virtual-memory arena configuration.
// Reserves a large contiguous VA range and commits pages on demand with zero pointer relocation.
struct VirtualArenaConfig {
    usize reserve_bytes = kDefaultVirtualReserve;
    usize commit_granularity = usize{64} * 1024;
    cstr debug_name = "arena";
    MemTag tag = MemTag::General;
};

// Move-only VM reserve/commit/decommit/release storage policy.
class VirtualStorage {
public:
    static constexpr bool kDefaultDecommit = false;

    explicit VirtualStorage(VirtualArenaConfig config = {}) noexcept;
    ~VirtualStorage() noexcept { release(); }

    VirtualStorage(const VirtualStorage&) = delete;
    VirtualStorage& operator=(const VirtualStorage&) = delete;

    VirtualStorage(VirtualStorage&& other) noexcept;
    VirtualStorage& operator=(VirtualStorage&& other) noexcept;

    [[nodiscard]] byte* data() noexcept { return base_; }
    [[nodiscard]] const byte* data() const noexcept { return base_; }
    [[nodiscard]] usize capacity() const noexcept { return reserved_; }
    [[nodiscard]] usize committed() const noexcept { return committed_; }
    [[nodiscard]] usize reserved() const noexcept { return reserved_; }
    [[nodiscard]] cstr debug_name() const noexcept { return debug_name_; }
    [[nodiscard]] MemTag tag() const noexcept { return tag_; }

    [[nodiscard]] bool ensure_committed(usize end) noexcept { return end <= committed_ || commit_to(end); }
    void on_reset(bool decommit_excess) noexcept;
    void release() noexcept;

private:
    [[nodiscard]] bool commit_to(usize end) noexcept;

    byte* base_ = nullptr;
    usize reserved_ = 0;
    usize committed_ = 0;
    usize commit_granularity_ = usize{64} * 1024;
    cstr debug_name_ = "arena";
    MemTag tag_ = MemTag::General;
};

// Scoped area storage: VirtualStorage configured to decommit excess pages on reset().
class AreaStorage : public VirtualStorage {
public:
    static constexpr bool kDefaultDecommit = true;

    explicit AreaStorage(VirtualArenaConfig config = VirtualArenaConfig{usize{64} * 1024 * 1024, usize{64} * 1024,
                                                                        "area", MemTag::Area}) noexcept
        : VirtualStorage(config) {}
};

// Generic zero-vtable linear arena parameterized on a storage policy.
template <IArenaStorage Storage> class BasicArena {
public:
    using StorageType = Storage;
    using Mark = ArenaMark;

    BasicArena() noexcept(std::is_nothrow_default_constructible_v<Storage>)
        requires std::default_initializable<Storage>
    = default;

    template <class... Args>
        requires(sizeof...(Args) >= 1) && (!std::same_as<std::remove_cvref_t<Args>, BasicArena> && ...) &&
                std::constructible_from<Storage, Args...>
    explicit BasicArena(Args&&... args) noexcept(std::is_nothrow_constructible_v<Storage, Args...>)
        : storage_(std::forward<Args>(args)...) {}

    ~BasicArena() = default;
    BasicArena(const BasicArena&) = delete;
    BasicArena& operator=(const BasicArena&) = delete;

    BasicArena(BasicArena&& other) noexcept
        requires std::movable<Storage>
        : storage_(std::move(other.storage_)) {
        cursor_.take(other.cursor_);
    }

    BasicArena& operator=(BasicArena&& other) noexcept
        requires std::movable<Storage>
    {
        if (this == &other) return *this;
        storage_ = std::move(other.storage_);
        cursor_.take(other.cursor_);
        return *this;
    }

    [[nodiscard]] void* alloc_bytes_no_zero(usize size, usize alignment = kDefaultAlign) noexcept {
        byte* const base = storage_.data();
        byte* const ptr = detail::aligned_block(base, storage_.capacity(), cursor_.used, size, alignment);
        if (!ptr) return nullptr;
        const usize end = static_cast<usize>(ptr - base) + size;
        if (!storage_.ensure_committed(end)) return nullptr;
        asan_unpoison_region(ptr, size);
        cursor_.advance(end, ptr);
        return ptr;
    }

    [[nodiscard]] void* alloc_bytes(usize size, usize alignment = kDefaultAlign) noexcept {
        void* const ptr = alloc_bytes_no_zero(size, alignment);
        if (ptr != nullptr && size > 0) std::memset(ptr, 0, size);
        return ptr;
    }

    [[nodiscard]] void* calloc(usize count, usize elem_size, usize alignment = kDefaultAlign) noexcept {
        return detail::calloc_bytes(*this, count, elem_size, alignment);
    }

    [[nodiscard]] void* realloc_bytes_no_zero(void* ptr, usize old_size, usize new_size,
                                              usize alignment = kDefaultAlign) noexcept {
        return realloc_bytes_impl(ptr, old_size, new_size, alignment, false);
    }

    [[nodiscard]] void* realloc_bytes(void* ptr, usize old_size, usize new_size,
                                      usize alignment = kDefaultAlign) noexcept {
        return realloc_bytes_impl(ptr, old_size, new_size, alignment, true);
    }

    bool free_last(const void* ptr) noexcept { return cursor_.free_last(storage_.data(), ptr); }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* alloc(usize count = 1) noexcept {
        return detail::alloc_typed<T>(*this, count, true);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* alloc_no_zero(usize count = 1) noexcept {
        return detail::alloc_typed<T>(*this, count, false);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] MutSpan<T> alloc_span(usize count) noexcept {
        return detail::alloc_span_typed<T>(*this, count, true);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] MutSpan<T> alloc_span_no_zero(usize count) noexcept {
        return detail::alloc_span_typed<T>(*this, count, false);
    }

    template <class T>
        requires std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>
    [[nodiscard]] T* realloc(T* ptr, usize old_count, usize new_count) noexcept {
        return detail::realloc_typed<T>(*this, ptr, old_count, new_count, true);
    }

    template <class T>
        requires std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>
    [[nodiscard]] T* realloc_no_zero(T* ptr, usize old_count, usize new_count) noexcept {
        return detail::realloc_typed<T>(*this, ptr, old_count, new_count, false);
    }

    template <class T, class... Args>
        requires std::is_trivially_destructible_v<T> && std::constructible_from<T, Args...>
    [[nodiscard]] T* make(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
        return detail::make_in<T>(*this, std::forward<Args>(args)...);
    }

    template <class T>
        requires std::is_trivially_copyable_v<std::remove_const_t<T>> &&
                 std::is_trivially_destructible_v<std::remove_const_t<T>>
    [[nodiscard]] MutSpan<std::remove_const_t<T>> clone(std::span<T> src) noexcept {
        return detail::clone_span(*this, src);
    }

    [[nodiscard]] ZStrView dup_string(StrView text) noexcept { return detail::dup_string_into(*this, text); }
    [[nodiscard]] ArenaMark mark() const noexcept { return cursor_.mark(); }
    [[nodiscard]] bool owns(const void* ptr) const noexcept {
        return detail::contains(storage_.data(), storage_.capacity(), ptr);
    }
    void rewind(ArenaMark saved) noexcept { cursor_.rewind(storage_.data(), saved); }
    void reset(bool decommit_excess = Storage::kDefaultDecommit) noexcept {
        cursor_.reset(storage_.data());
        storage_.on_reset(decommit_excess);
    }

    [[nodiscard]] usize used() const noexcept { return cursor_.used; }
    [[nodiscard]] usize capacity() const noexcept { return storage_.capacity(); }
    [[nodiscard]] usize remaining() const noexcept { return storage_.capacity() - cursor_.used; }
    [[nodiscard]] usize high_water() const noexcept { return cursor_.peak; }
    [[nodiscard]] Storage& storage() noexcept { return storage_; }
    [[nodiscard]] const Storage& storage() const noexcept { return storage_; }

    [[nodiscard]] usize committed() const noexcept
        requires requires(const Storage& s) { s.committed(); }
    {
        return storage_.committed();
    }
    [[nodiscard]] usize reserved() const noexcept
        requires requires(const Storage& s) { s.reserved(); }
    {
        return storage_.reserved();
    }
    [[nodiscard]] cstr debug_name() const noexcept
        requires requires(const Storage& s) { s.debug_name(); }
    {
        return storage_.debug_name();
    }
    [[nodiscard]] MemTag tag() const noexcept
        requires requires(const Storage& s) { s.tag(); }
    {
        return storage_.tag();
    }

private:
    [[nodiscard]] void* realloc_in_place(byte* base, void* ptr, usize ptr_off, usize old_size, usize new_size,
                                         bool zero_tail) noexcept {
        if (new_size <= old_size) {
            asan_poison_region(base + ptr_off + new_size, old_size - new_size);
            cursor_.used = ptr_off + new_size;
            return ptr;
        }
        if (new_size > storage_.capacity() - ptr_off) return nullptr;
        const usize new_end = ptr_off + new_size;
        if (!storage_.ensure_committed(new_end)) return nullptr;
        byte* const tail = base + ptr_off + old_size;
        const usize grow_bytes = new_size - old_size;
        asan_unpoison_region(tail, grow_bytes);
        if (zero_tail) std::memset(tail, 0, grow_bytes);
        cursor_.advance(new_end, ptr);
        return ptr;
    }

    [[nodiscard]] void* realloc_bytes_impl(void* ptr, usize old_size, usize new_size, usize alignment,
                                           bool zero_tail) noexcept {
        if (!is_power_of_two(alignment)) return nullptr;
        if (new_size == 0) {
            free_last(ptr);
            return nullptr;
        }
        if (ptr == nullptr) {
            return zero_tail ? alloc_bytes(new_size, alignment) : alloc_bytes_no_zero(new_size, alignment);
        }

        byte* const base = storage_.data();
        usize ptr_off = 0;
        if (detail::is_last_alloc_tail(cursor_, base, ptr, old_size, alignment, ptr_off)) {
            return realloc_in_place(base, ptr, ptr_off, old_size, new_size, zero_tail);
        }

        if (new_size <= old_size && (reinterpret_cast<uptr>(ptr) & (alignment - 1u)) == 0u) return ptr;

        void* const fresh = alloc_bytes_no_zero(new_size, alignment);
        if (!fresh) return nullptr;
        const usize copy_bytes = std::min(old_size, new_size);
        if (copy_bytes > 0) std::memcpy(fresh, ptr, copy_bytes);
        if (zero_tail && new_size > old_size) {
            std::memset(static_cast<byte*>(fresh) + old_size, 0, new_size - old_size);
        }
        return fresh;
    }

    Storage storage_;
    detail::ArenaCursor cursor_;
};

using LinearArena = BasicArena<BorrowedStorage>;
template <usize N, usize Align = kDefaultAlign> using InlineArena = BasicArena<InlineStorage<N, Align>>;
using VirtualArena = BasicArena<VirtualStorage>;
using AreaArena = BasicArena<AreaStorage>;

template <class Arena>
    requires IArena<Arena>
class ArenaScope {
public:
    explicit ArenaScope(Arena& arena) noexcept : arena_(arena), mark_(arena.mark()) {}
    ~ArenaScope() noexcept { arena_.rewind(mark_); }

    ArenaScope(const ArenaScope&) = delete;
    ArenaScope& operator=(const ArenaScope&) = delete;

private:
    Arena& arena_;
    ArenaMark mark_;
};

namespace detail {

struct ArenaRefOps {
    void* (*alloc_bytes)(void*, usize, usize) noexcept;
    void* (*alloc_bytes_no_zero)(void*, usize, usize) noexcept;
    void* (*realloc_bytes)(void*, void*, usize, usize, usize) noexcept;
    void* (*realloc_bytes_no_zero)(void*, void*, usize, usize, usize) noexcept;
    bool (*free_last)(void*, const void*) noexcept;
    ArenaMark (*mark)(const void*) noexcept;
    void (*rewind)(void*, ArenaMark) noexcept;
    bool (*owns)(const void*, const void*) noexcept;
};

template <class Arena>
inline constexpr ArenaRefOps kArenaRefOps{
    [](void* ctx, usize size, usize alignment) noexcept -> void* {
        return static_cast<Arena*>(ctx)->alloc_bytes(size, alignment);
    },
    [](void* ctx, usize size, usize alignment) noexcept -> void* {
        return static_cast<Arena*>(ctx)->alloc_bytes_no_zero(size, alignment);
    },
    [](void* ctx, void* ptr, usize old_size, usize new_size, usize alignment) noexcept -> void* {
        return static_cast<Arena*>(ctx)->realloc_bytes(ptr, old_size, new_size, alignment);
    },
    [](void* ctx, void* ptr, usize old_size, usize new_size, usize alignment) noexcept -> void* {
        return static_cast<Arena*>(ctx)->realloc_bytes_no_zero(ptr, old_size, new_size, alignment);
    },
    [](void* ctx, const void* ptr) noexcept -> bool { return static_cast<Arena*>(ctx)->free_last(ptr); },
    [](const void* ctx) noexcept -> ArenaMark { return static_cast<const Arena*>(ctx)->mark(); },
    [](void* ctx, ArenaMark saved) noexcept { static_cast<Arena*>(ctx)->rewind(saved); },
    [](const void* ctx, const void* ptr) noexcept -> bool { return static_cast<const Arena*>(ctx)->owns(ptr); },
};

} // namespace detail

// Cheap non-owning type-erased arena handle for runtime substitution through std::pmr bridges.
class ArenaRef {
public:
    using Mark = ArenaMark;

    template <class Arena>
        requires IArena<Arena> && (!std::same_as<std::remove_cvref_t<Arena>, ArenaRef>)
    ArenaRef(Arena& arena) noexcept : ctx_(&arena), ops_(&detail::kArenaRefOps<Arena>) {}

    [[nodiscard]] void* alloc_bytes(usize size, usize alignment = kDefaultAlign) noexcept {
        return ops_->alloc_bytes(ctx_, size, alignment);
    }

    [[nodiscard]] void* alloc_bytes_no_zero(usize size, usize alignment = kDefaultAlign) noexcept {
        return ops_->alloc_bytes_no_zero(ctx_, size, alignment);
    }

    [[nodiscard]] void* calloc(usize count, usize elem_size, usize alignment = kDefaultAlign) noexcept {
        return detail::calloc_bytes(*this, count, elem_size, alignment);
    }

    [[nodiscard]] void* realloc_bytes(void* ptr, usize old_size, usize new_size,
                                      usize alignment = kDefaultAlign) noexcept {
        return ops_->realloc_bytes(ctx_, ptr, old_size, new_size, alignment);
    }

    [[nodiscard]] void* realloc_bytes_no_zero(void* ptr, usize old_size, usize new_size,
                                              usize alignment = kDefaultAlign) noexcept {
        return ops_->realloc_bytes_no_zero(ctx_, ptr, old_size, new_size, alignment);
    }

    bool free_last(const void* ptr) noexcept { return ops_->free_last(ctx_, ptr); }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* alloc(usize count = 1) noexcept {
        return detail::alloc_typed<T>(*this, count, true);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* alloc_no_zero(usize count = 1) noexcept {
        return detail::alloc_typed<T>(*this, count, false);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] MutSpan<T> alloc_span(usize count) noexcept {
        return detail::alloc_span_typed<T>(*this, count, true);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] MutSpan<T> alloc_span_no_zero(usize count) noexcept {
        return detail::alloc_span_typed<T>(*this, count, false);
    }

    template <class T>
        requires std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>
    [[nodiscard]] T* realloc(T* ptr, usize old_count, usize new_count) noexcept {
        return detail::realloc_typed<T>(*this, ptr, old_count, new_count, true);
    }

    template <class T>
        requires std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>
    [[nodiscard]] T* realloc_no_zero(T* ptr, usize old_count, usize new_count) noexcept {
        return detail::realloc_typed<T>(*this, ptr, old_count, new_count, false);
    }

    template <class T, class... Args>
        requires std::is_trivially_destructible_v<T> && std::constructible_from<T, Args...>
    [[nodiscard]] T* make(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
        return detail::make_in<T>(*this, std::forward<Args>(args)...);
    }

    template <class T>
        requires std::is_trivially_copyable_v<std::remove_const_t<T>> &&
                 std::is_trivially_destructible_v<std::remove_const_t<T>>
    [[nodiscard]] MutSpan<std::remove_const_t<T>> clone(std::span<T> src) noexcept {
        return detail::clone_span(*this, src);
    }

    [[nodiscard]] ZStrView dup_string(StrView text) noexcept { return detail::dup_string_into(*this, text); }

    [[nodiscard]] ArenaMark mark() const noexcept { return ops_->mark(ctx_); }
    void rewind(ArenaMark saved) noexcept { ops_->rewind(ctx_, saved); }
    [[nodiscard]] bool owns(const void* ptr) const noexcept { return ops_->owns(ctx_, ptr); }

private:
    void* ctx_;
    const detail::ArenaRefOps* ops_;
};

static_assert(IArenaStorage<BorrowedStorage> && IArenaStorage<InlineStorage<64>> && IArenaStorage<VirtualStorage> &&
              IArenaStorage<AreaStorage> && !std::is_polymorphic_v<AreaStorage>);
static_assert(IArena<LinearArena> && IArena<InlineArena<64>> && IArena<VirtualArena> && IArena<AreaArena> &&
              IArena<ArenaRef>);
static_assert(!std::is_polymorphic_v<LinearArena> && !std::is_polymorphic_v<InlineArena<64>> &&
              !std::is_polymorphic_v<VirtualArena> && !std::is_polymorphic_v<AreaArena> &&
              !std::is_polymorphic_v<ArenaRef>);

// Borrow the concrete arena directly. Pass an ArenaRef for runtime selection.
template <IArena Arena> class ArenaMemoryResource final : public std::pmr::memory_resource {
public:
    explicit ArenaMemoryResource(Arena& arena,
                                 std::pmr::memory_resource* overflow = std::pmr::null_memory_resource()) noexcept
        : arena_(arena), overflow_(overflow != nullptr ? overflow : std::pmr::null_memory_resource()) {}

    [[nodiscard]] ArenaRef arena() const noexcept { return arena_; }

protected:
    void* do_allocate(usize bytes, usize alignment) override {
        if (!is_power_of_two(alignment)) throw std::bad_alloc{};
        if (void* ptr = arena_.alloc_bytes_no_zero(bytes, alignment)) return ptr;
        return overflow_->allocate(bytes, alignment);
    }

    void do_deallocate(void* ptr, usize bytes, usize alignment) override {
        if (ptr == nullptr || arena_.owns(ptr)) return;
        overflow_->deallocate(ptr, bytes, alignment);
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == &other;
    }

private:
    Arena& arena_;
    std::pmr::memory_resource* overflow_;
};

template <class T> using ArenaVec = std::pmr::vector<T>;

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

} // namespace engine::core
