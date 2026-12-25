#pragma once

#include <engine/core/memory/arena_basic.hpp>

#include <concepts>
#include <memory_resource>
#include <new>
#include <span>
#include <type_traits>
#include <utility>

namespace core {} // namespace core

namespace core::detail {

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
        return static_cast<Arena*>(ctx)->AllocBytes(size, alignment);
    },
    [](void* ctx, usize size, usize alignment) noexcept -> void* {
        return static_cast<Arena*>(ctx)->AllocBytesNoZero(size, alignment);
    },
    [](void* ctx, void* ptr, usize old_size, usize new_size, usize alignment) noexcept -> void* {
        return static_cast<Arena*>(ctx)->ReallocBytes(ptr, old_size, new_size, alignment);
    },
    [](void* ctx, void* ptr, usize old_size, usize new_size, usize alignment) noexcept -> void* {
        return static_cast<Arena*>(ctx)->ReallocBytesNoZero(ptr, old_size, new_size, alignment);
    },
    [](void* ctx, const void* ptr) noexcept -> bool { return static_cast<Arena*>(ctx)->FreeLast(ptr); },
    [](const void* ctx) noexcept -> ArenaMark { return static_cast<const Arena*>(ctx)->Mark(); },
    [](void* ctx, ArenaMark saved) noexcept { static_cast<Arena*>(ctx)->Rewind(saved); },
    [](const void* ctx, const void* ptr) noexcept -> bool { return static_cast<const Arena*>(ctx)->Owns(ptr); },
};

} // namespace core::detail

namespace core {

// Cheap non-owning type-erased arena handle for runtime substitution through std::pmr bridges.
class ArenaRef {
public:
    using MarkType = ArenaMark;

    template <class Arena>
        requires IArena<Arena> && (!std::same_as<std::remove_cvref_t<Arena>, ArenaRef>)
    ArenaRef(Arena& arena) noexcept : m_ctx(&arena), m_ops(&detail::kArenaRefOps<Arena>) {}

    [[nodiscard]] void* AllocBytes(usize size, usize alignment = kDefaultAlign) noexcept {
        return m_ops->alloc_bytes(m_ctx, size, alignment);
    }

    [[nodiscard]] void* AllocBytesNoZero(usize size, usize alignment = kDefaultAlign) noexcept {
        return m_ops->alloc_bytes_no_zero(m_ctx, size, alignment);
    }

    [[nodiscard]] void* Calloc(usize count, usize elem_size, usize alignment = kDefaultAlign) noexcept {
        return detail::CallocBytes(*this, count, elem_size, alignment);
    }

    [[nodiscard]] void* ReallocBytes(void* ptr, usize old_size, usize new_size,
                                     usize alignment = kDefaultAlign) noexcept {
        return m_ops->realloc_bytes(m_ctx, ptr, old_size, new_size, alignment);
    }

    [[nodiscard]] void* ReallocBytesNoZero(void* ptr, usize old_size, usize new_size,
                                           usize alignment = kDefaultAlign) noexcept {
        return m_ops->realloc_bytes_no_zero(m_ctx, ptr, old_size, new_size, alignment);
    }

    bool FreeLast(const void* ptr) noexcept { return m_ops->free_last(m_ctx, ptr); }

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

    [[nodiscard]] ArenaMark Mark() const noexcept { return m_ops->mark(m_ctx); }
    void Rewind(ArenaMark saved) noexcept { m_ops->rewind(m_ctx, saved); }
    [[nodiscard]] bool Owns(const void* ptr) const noexcept { return m_ops->owns(m_ctx, ptr); }

private:
    void* m_ctx;
    const detail::ArenaRefOps* m_ops;
};

inline constexpr usize kArenaConceptInlineBytes = 64u;
static_assert(IArena<LinearArena> && IArena<InlineArena<kArenaConceptInlineBytes>> && IArena<VirtualArena> &&
              IArena<AreaArena> && IArena<ArenaRef>);
static_assert(!std::is_polymorphic_v<LinearArena> && !std::is_polymorphic_v<InlineArena<kArenaConceptInlineBytes>> &&
              !std::is_polymorphic_v<VirtualArena> && !std::is_polymorphic_v<AreaArena> &&
              !std::is_polymorphic_v<ArenaRef>);

// Borrow the concrete arena directly. Pass an ArenaRef for runtime selection.
template <IArena ArenaT> class ArenaMemoryResource final : public std::pmr::memory_resource {
public:
    explicit ArenaMemoryResource(ArenaT& arena,
                                 std::pmr::memory_resource* overflow = std::pmr::null_memory_resource()) noexcept
        : m_arena(arena), m_overflow(overflow != nullptr ? overflow : std::pmr::null_memory_resource()) {}

    [[nodiscard]] ArenaRef Arena() const noexcept { return m_arena; }

protected:
    void* do_allocate(usize bytes, usize alignment) override {
        if (!IsPowerOfTwo(alignment)) throw std::bad_alloc{};
        if (void* ptr = m_arena.AllocBytesNoZero(bytes, alignment)) return ptr;
        return m_overflow->allocate(bytes, alignment);
    }

    void do_deallocate(void* ptr, usize bytes, usize alignment) override {
        if (ptr == nullptr || m_arena.Owns(ptr)) return;
        m_overflow->deallocate(ptr, bytes, alignment);
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == &other;
    }

private:
    ArenaT& m_arena;
    std::pmr::memory_resource* m_overflow;
};

template <class T> using ArenaVec = std::pmr::vector<T>;

} // namespace core
