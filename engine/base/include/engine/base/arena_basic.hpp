#pragma once

#include <engine/base/arena_storage.hpp>

#include <algorithm>
#include <concepts>
#include <cstring>
#include <span>
#include <type_traits>
#include <utility>

namespace core {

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
    [[nodiscard]] usize size() const noexcept { return cursor_.used; }
    [[nodiscard]] bool empty() const noexcept { return cursor_.used == 0u; }
    [[nodiscard]] usize capacity() const noexcept { return storage_.capacity(); }
    [[nodiscard]] usize max_size() const noexcept { return storage_.capacity(); }
    [[nodiscard]] usize remaining() const noexcept { return storage_.capacity() - cursor_.used; }
    [[nodiscard]] usize high_water() const noexcept { return cursor_.peak; }
    void clear() noexcept { reset(); }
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

} // namespace core
