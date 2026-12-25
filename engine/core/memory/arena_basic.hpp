#pragma once

#include <engine/core/memory/arena_storage.hpp>

#include <algorithm>
#include <concepts>
#include <cstring>
#include <span>
#include <type_traits>
#include <utility>

namespace core {

// Generic zero-vtable linear arena parameterized on a storage policy.
template <IArenaStorage StorageT> class BasicArena {
public:
    using StorageType = StorageT;
    using MarkType = ArenaMark;

    BasicArena() noexcept(std::is_nothrow_default_constructible_v<StorageT>)
        requires std::default_initializable<StorageT>
    = default;

    template <class... Args>
        requires(sizeof...(Args) >= 1) && (!std::same_as<std::remove_cvref_t<Args>, BasicArena> && ...) &&
                std::constructible_from<StorageT, Args...>
    explicit BasicArena(Args&&... args) noexcept(std::is_nothrow_constructible_v<StorageT, Args...>)
        : m_storage(std::forward<Args>(args)...) {}

    ~BasicArena() = default;
    BasicArena(const BasicArena&) = delete;
    BasicArena& operator=(const BasicArena&) = delete;

    BasicArena(BasicArena&& other) noexcept
        requires std::movable<StorageT>
        : m_storage(std::move(other.m_storage)) {
        m_cursor.Take(other.m_cursor);
    }

    BasicArena& operator=(BasicArena&& other) noexcept
        requires std::movable<StorageT>
    {
        if (this == &other) return *this;
        m_storage = std::move(other.m_storage);
        m_cursor.Take(other.m_cursor);
        return *this;
    }

    [[nodiscard]] void* AllocBytesNoZero(usize size, usize alignment = kDefaultAlign) noexcept {
        byte* const base = m_storage.data();
        byte* const ptr = detail::AlignedBlock(base, m_storage.capacity(), m_cursor.used, size, alignment);
        if (!ptr) return nullptr;
        const usize end = static_cast<usize>(ptr - base) + size;
        if (!m_storage.EnsureCommitted(end)) return nullptr;
        AsanUnpoisonRegion(ptr, size);
        m_cursor.Advance(end, ptr);
        return ptr;
    }

    [[nodiscard]] void* AllocBytes(usize size, usize alignment = kDefaultAlign) noexcept {
        void* const ptr = AllocBytesNoZero(size, alignment);
        if (ptr != nullptr && size > 0) std::memset(ptr, 0, size);
        return ptr;
    }

    [[nodiscard]] void* Calloc(usize count, usize elem_size, usize alignment = kDefaultAlign) noexcept {
        return detail::CallocBytes(*this, count, elem_size, alignment);
    }

    [[nodiscard]] void* ReallocBytesNoZero(void* ptr, usize old_size, usize new_size,
                                           usize alignment = kDefaultAlign) noexcept {
        return ReallocBytesImpl(ptr, old_size, new_size, alignment, false);
    }

    [[nodiscard]] void* ReallocBytes(void* ptr, usize old_size, usize new_size,
                                     usize alignment = kDefaultAlign) noexcept {
        return ReallocBytesImpl(ptr, old_size, new_size, alignment, true);
    }

    bool FreeLast(const void* ptr) noexcept { return m_cursor.FreeLast(m_storage.data(), ptr); }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* Alloc(usize count = 1) noexcept {
        return detail::AllocTyped<T>(*this, count, true);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* AllocNoZero(usize count = 1) noexcept {
        return detail::AllocTyped<T>(*this, count, false);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] MutSpan<T> AllocSpan(usize count) noexcept {
        return detail::AllocSpanTyped<T>(*this, count, true);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] MutSpan<T> AllocSpanNoZero(usize count) noexcept {
        return detail::AllocSpanTyped<T>(*this, count, false);
    }

    template <class T>
        requires std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>
    [[nodiscard]] T* Realloc(T* ptr, usize old_count, usize new_count) noexcept {
        return detail::ReallocTyped<T>(*this, ptr, old_count, new_count, true);
    }

    template <class T>
        requires std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>
    [[nodiscard]] T* ReallocNoZero(T* ptr, usize old_count, usize new_count) noexcept {
        return detail::ReallocTyped<T>(*this, ptr, old_count, new_count, false);
    }

    template <class T, class... Args>
        requires std::is_trivially_destructible_v<T> && std::constructible_from<T, Args...>
    [[nodiscard]] T* Make(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
        return detail::MakeIn<T>(*this, std::forward<Args>(args)...);
    }

    template <class T>
        requires std::is_trivially_copyable_v<std::remove_const_t<T>> &&
                 std::is_trivially_destructible_v<std::remove_const_t<T>>
    [[nodiscard]] MutSpan<std::remove_const_t<T>> Clone(std::span<T> src) noexcept {
        return detail::CloneSpan(*this, src);
    }

    [[nodiscard]] ZStrView DupString(StrView text) noexcept { return detail::DupStringInto(*this, text); }
    [[nodiscard]] ArenaMark Mark() const noexcept { return m_cursor.Mark(); }
    [[nodiscard]] bool Owns(const void* ptr) const noexcept {
        return detail::Contains(m_storage.data(), m_storage.capacity(), ptr);
    }
    void Rewind(ArenaMark saved) noexcept { m_cursor.Rewind(m_storage.data(), saved); }
    void Reset(bool decommit_excess = StorageT::kDefaultDecommit) noexcept {
        m_cursor.Reset(m_storage.data());
        m_storage.OnReset(decommit_excess);
    }

    [[nodiscard]] usize Used() const noexcept { return m_cursor.used; }
    [[nodiscard]] usize size() const noexcept { return m_cursor.used; }
    [[nodiscard]] bool empty() const noexcept { return m_cursor.used == 0u; }
    [[nodiscard]] usize capacity() const noexcept { return m_storage.capacity(); }
    [[nodiscard]] usize MaxSize() const noexcept { return m_storage.capacity(); }
    [[nodiscard]] usize Remaining() const noexcept { return m_storage.capacity() - m_cursor.used; }
    [[nodiscard]] usize HighWater() const noexcept { return m_cursor.peak; }
    void clear() noexcept { Reset(); }
    [[nodiscard]] StorageT& Storage() noexcept { return m_storage; }
    [[nodiscard]] const StorageT& Storage() const noexcept { return m_storage; }

    [[nodiscard]] usize Committed() const noexcept
        requires requires(const StorageT& s) { s.Committed(); }
    {
        return m_storage.Committed();
    }
    [[nodiscard]] usize Reserved() const noexcept
        requires requires(const StorageT& s) { s.Reserved(); }
    {
        return m_storage.Reserved();
    }
    [[nodiscard]] cstr DebugName() const noexcept
        requires requires(const StorageT& s) { s.DebugName(); }
    {
        return m_storage.DebugName();
    }
    [[nodiscard]] MemTag Tag() const noexcept
        requires requires(const StorageT& s) { s.Tag(); }
    {
        return m_storage.Tag();
    }

private:
    [[nodiscard]] void* ReallocInPlace(byte* base, void* ptr, usize ptr_off, usize old_size, usize new_size,
                                       bool zero_tail) noexcept {
        if (new_size <= old_size) {
            AsanPoisonRegion(base + ptr_off + new_size, old_size - new_size);
            m_cursor.used = ptr_off + new_size;
            return ptr;
        }
        if (new_size > m_storage.capacity() - ptr_off) return nullptr;
        const usize new_end = ptr_off + new_size;
        if (!m_storage.EnsureCommitted(new_end)) return nullptr;
        byte* const tail = base + ptr_off + old_size;
        const usize grow_bytes = new_size - old_size;
        AsanUnpoisonRegion(tail, grow_bytes);
        if (zero_tail) std::memset(tail, 0, grow_bytes);
        m_cursor.Advance(new_end, ptr);
        return ptr;
    }

    [[nodiscard]] void* ReallocBytesImpl(void* ptr, usize old_size, usize new_size, usize alignment,
                                         bool zero_tail) noexcept {
        if (!IsPowerOfTwo(alignment)) return nullptr;
        if (new_size == 0) {
            FreeLast(ptr);
            return nullptr;
        }
        if (ptr == nullptr) {
            return zero_tail ? AllocBytes(new_size, alignment) : AllocBytesNoZero(new_size, alignment);
        }

        byte* const base = m_storage.data();
        usize ptr_off = 0;
        if (detail::IsLastAllocTail(m_cursor, base, ptr, old_size, alignment, ptr_off)) {
            return ReallocInPlace(base, ptr, ptr_off, old_size, new_size, zero_tail);
        }

        if (new_size <= old_size && (reinterpret_cast<uptr>(ptr) & (alignment - 1u)) == 0u) return ptr;

        void* const fresh = AllocBytesNoZero(new_size, alignment);
        if (!fresh) return nullptr;
        const usize copy_bytes = std::min(old_size, new_size);
        if (copy_bytes > 0) std::memcpy(fresh, ptr, copy_bytes);
        if (zero_tail && new_size > old_size) {
            std::memset(static_cast<byte*>(fresh) + old_size, 0, new_size - old_size);
        }
        return fresh;
    }

    StorageT m_storage;
    detail::ArenaCursor m_cursor;
};

using LinearArena = BasicArena<BorrowedStorage>;
template <usize N, usize Align = kDefaultAlign> using InlineArena = BasicArena<InlineStorage<N, Align>>;
using VirtualArena = BasicArena<VirtualStorage>;
using AreaArena = BasicArena<AreaStorage>;

template <class Arena>
    requires IArena<Arena>
class ArenaScope {
public:
    explicit ArenaScope(Arena& arena) noexcept : m_arena(arena), m_mark(arena.Mark()) {}
    ~ArenaScope() noexcept { m_arena.Rewind(m_mark); }

    ArenaScope(const ArenaScope&) = delete;
    ArenaScope& operator=(const ArenaScope&) = delete;

private:
    Arena& m_arena;
    ArenaMark m_mark;
};

} // namespace core
