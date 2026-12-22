#pragma once

#include <engine/base/arena_basic.hpp>

#include <concepts>
#include <memory_resource>
#include <new>
#include <span>
#include <type_traits>
#include <utility>

namespace core {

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

} // namespace core
