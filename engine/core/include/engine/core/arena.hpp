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
#include <type_traits>
#include <utility>
#include <vector>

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

struct ArenaCursor {
    usize used{};
    usize peak{};
    u64 generation{};

    [[nodiscard]] ArenaMark mark() const noexcept { return {used, this, generation}; }

    void advance(usize end) noexcept {
        used = end;
        peak = std::max(peak, used);
    }

    void rewind(byte* base, ArenaMark saved) noexcept {
        if (saved.owner != this || saved.generation != generation || saved.offset >= used) return;
        asan_poison_region(base + saved.offset, used - saved.offset);
        used = saved.offset;
    }

    void reset(byte* base) noexcept {
        asan_poison_region(base, used);
        used = 0;
        ++generation;
    }

    void take(ArenaCursor& source) noexcept {
        used = std::exchange(source.used, 0);
        peak = std::exchange(source.peak, 0);
        ++generation;
        ++source.generation;
    }
};

} // namespace detail

// Minimal zero-vtable arena contract shared by LinearArena, VirtualArena, and ArenaRef.
template <class T>
concept IArena =
    requires(T& arena, const T& const_arena, usize size, usize alignment, ArenaMark saved, const void* ptr) {
        { arena.alloc_bytes(size, alignment) } noexcept -> std::same_as<void*>;
        { const_arena.mark() } noexcept -> std::same_as<ArenaMark>;
        { arena.rewind(saved) } noexcept -> std::same_as<void>;
        { const_arena.owns(ptr) } noexcept -> std::same_as<bool>;
    };

class ArenaOperations {
public:
    using Mark = ArenaMark;

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* alloc(this auto& arena, usize count = 1) noexcept {
        if (count == 0) return nullptr;
        if (count > std::numeric_limits<usize>::max() / sizeof(T)) return nullptr;
        return static_cast<T*>(arena.alloc_bytes(count * sizeof(T), alignof(T)));
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] MutSpan<T> alloc_span(this auto& arena, usize count) noexcept {
        if (count == 0) return {};
        T* ptr = arena.template alloc<T>(count);
        return ptr ? MutSpan<T>{ptr, count} : MutSpan<T>{};
    }

    // Copies UTF-8 bytes into arena with trailing NUL so result is a zero-copy ZStrView.
    [[nodiscard]] ZStrView dup_string(this auto& arena, StrView text) noexcept {
        if (text.size() == std::numeric_limits<usize>::max()) return {};
        c8* dst = arena.template alloc<c8>(text.size() + 1);
        if (dst == nullptr) return {};
        if (!text.empty()) std::memcpy(dst, text.data(), text.size());
        dst[text.size()] = '\0';
        return ZStrView{dst, text.size()};
    }

protected:
    constexpr ArenaOperations() noexcept = default;

    [[nodiscard]] static byte* aligned_block(byte* base, usize capacity, usize offset, usize size,
                                             usize alignment) noexcept {
        if (!base || !is_power_of_two(alignment)) return nullptr;
        void* ptr = base + offset;
        usize space = capacity - offset;
        return static_cast<byte*>(std::align(alignment, size, ptr, space));
    }

    [[nodiscard]] static bool contains(const byte* base, usize capacity, const void* ptr) noexcept {
        if (!base || !ptr) return false;
        const uptr begin = reinterpret_cast<uptr>(base);
        const uptr addr = reinterpret_cast<uptr>(ptr);
        return addr >= begin && addr - begin < capacity;
    }
};

class LinearArena : public ArenaOperations {
public:
    LinearArena() noexcept = default;

    LinearArena(byte* base, usize capacity) noexcept : base_(base), capacity_(capacity) {
        asan_poison_region(base_, capacity_);
    }

    explicit LinearArena(MutByteSpan storage) noexcept : LinearArena(storage.data(), storage.size()) {}

    ~LinearArena() noexcept {
        if (base_ != nullptr && capacity_ > 0) {
            asan_unpoison_region(base_, capacity_);
        }
    }

    LinearArena(const LinearArena&) = delete;
    LinearArena& operator=(const LinearArena&) = delete;

    [[nodiscard]] void* alloc_bytes(usize size, usize alignment = kDefaultAlign) noexcept {
        byte* const ptr = aligned_block(base_, capacity_, cursor_.used, size, alignment);
        if (!ptr) return nullptr;
        asan_unpoison_region(ptr, size);
        cursor_.advance(static_cast<usize>(ptr - base_) + size);
        return ptr;
    }

    [[nodiscard]] ArenaMark mark() const noexcept { return cursor_.mark(); }
    [[nodiscard]] bool owns(const void* ptr) const noexcept { return contains(base_, capacity_, ptr); }
    void rewind(ArenaMark saved) noexcept { cursor_.rewind(base_, saved); }
    void reset() noexcept { cursor_.reset(base_); }

    [[nodiscard]] usize used() const noexcept { return cursor_.used; }
    [[nodiscard]] usize capacity() const noexcept { return capacity_; }
    [[nodiscard]] usize remaining() const noexcept { return capacity_ - cursor_.used; }
    [[nodiscard]] usize high_water() const noexcept { return cursor_.peak; }

private:
    byte* base_ = nullptr;
    usize capacity_ = 0;
    detail::ArenaCursor cursor_;
};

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

// Platform-backed growable virtual-memory arena contract.
// Reserves a large contiguous VA range (e.g. 256 MiB - 4 GiB) and commits 64 KiB pages on demand,
// guaranteeing zero pointer relocation as allocations grow.
struct VirtualArenaConfig {
    usize reserve_bytes = kDefaultVirtualReserve;
    usize commit_granularity = usize{64} * 1024;
    cstr debug_name = "arena";
    MemTag tag = MemTag::General;
};

// Concrete Tier-1 virtual-memory linear arena (zero-vtable concrete type).
class VirtualArena : public ArenaOperations {
public:
    explicit VirtualArena(VirtualArenaConfig config = {}) noexcept;
    ~VirtualArena() noexcept;

    VirtualArena(const VirtualArena&) = delete;
    VirtualArena& operator=(const VirtualArena&) = delete;

    VirtualArena(VirtualArena&& other) noexcept;
    VirtualArena& operator=(VirtualArena&& other) noexcept;

    [[nodiscard]] void* alloc_bytes(usize size, usize alignment = kDefaultAlign) noexcept {
        byte* const ptr = aligned_block(base_, reserved_, cursor_.used, size, alignment);
        if (!ptr) return nullptr;
        const usize end = static_cast<usize>(ptr - base_) + size;
        if (end > committed_ && !commit_to(end)) return nullptr;
        asan_unpoison_region(ptr, size);
        cursor_.advance(end);
        return ptr;
    }

    [[nodiscard]] ArenaMark mark() const noexcept { return cursor_.mark(); }
    [[nodiscard]] bool owns(const void* ptr) const noexcept { return contains(base_, reserved_, ptr); }
    void rewind(ArenaMark saved) noexcept { cursor_.rewind(base_, saved); }
    void reset(bool decommit_excess = false) noexcept;

    [[nodiscard]] usize used() const noexcept { return cursor_.used; }
    [[nodiscard]] usize committed() const noexcept { return committed_; }
    [[nodiscard]] usize reserved() const noexcept { return reserved_; }
    [[nodiscard]] usize high_water() const noexcept { return cursor_.peak; }
    [[nodiscard]] cstr debug_name() const noexcept { return debug_name_; }
    [[nodiscard]] MemTag tag() const noexcept { return tag_; }

private:
    [[nodiscard]] bool commit_to(usize end) noexcept;
    void release() noexcept;

    byte* base_ = nullptr;
    usize reserved_ = 0;
    usize committed_ = 0;
    usize commit_granularity_ = usize{64} * 1024;
    detail::ArenaCursor cursor_;
    cstr debug_name_ = "arena";
    MemTag tag_ = MemTag::General;
};

static_assert(!std::is_polymorphic_v<LinearArena>, "LinearArena must remain a zero-vtable concrete type");
static_assert(!std::is_polymorphic_v<VirtualArena>, "VirtualArena must remain a zero-vtable concrete type");

namespace detail {

struct ArenaRefOps {
    void* (*alloc_bytes)(void*, usize, usize) noexcept;
    ArenaMark (*mark)(const void*) noexcept;
    void (*rewind)(void*, ArenaMark) noexcept;
    bool (*owns)(const void*, const void*) noexcept;
};

template <class Arena>
inline constexpr ArenaRefOps kArenaRefOps{
    [](void* ctx, usize size, usize alignment) noexcept -> void* {
        return static_cast<Arena*>(ctx)->alloc_bytes(size, alignment);
    },
    [](const void* ctx) noexcept -> ArenaMark { return static_cast<const Arena*>(ctx)->mark(); },
    [](void* ctx, ArenaMark saved) noexcept { static_cast<Arena*>(ctx)->rewind(saved); },
    [](const void* ctx, const void* ptr) noexcept -> bool { return static_cast<const Arena*>(ctx)->owns(ptr); },
};

} // namespace detail

// Cheap non-owning type-erased arena handle for runtime substitution through std::pmr bridges.
class ArenaRef : public ArenaOperations {
public:
    template <class Arena>
        requires IArena<Arena> && (!std::same_as<std::remove_cvref_t<Arena>, ArenaRef>)
    ArenaRef(Arena& arena) noexcept : ctx_(&arena), ops_(&detail::kArenaRefOps<Arena>) {}

    [[nodiscard]] void* alloc_bytes(usize size, usize alignment = kDefaultAlign) noexcept {
        return ops_->alloc_bytes(ctx_, size, alignment);
    }
    [[nodiscard]] ArenaMark mark() const noexcept { return ops_->mark(ctx_); }
    void rewind(ArenaMark saved) noexcept { ops_->rewind(ctx_, saved); }
    [[nodiscard]] bool owns(const void* ptr) const noexcept { return ops_->owns(ctx_, ptr); }

private:
    void* ctx_;
    const detail::ArenaRefOps* ops_;
};

static_assert(IArena<LinearArena>, "LinearArena must model IArena");
static_assert(IArena<VirtualArena>, "VirtualArena must model IArena");
static_assert(IArena<ArenaRef>, "ArenaRef must model IArena");
static_assert(!std::is_polymorphic_v<ArenaRef>, "ArenaRef must remain a zero-vtable value type");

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
        if (void* ptr = arena_.alloc_bytes(bytes, alignment)) return ptr;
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

// Tier-4a: Scoped resettable area arena.
class AreaArena : public ArenaOperations {
public:
    explicit AreaArena(VirtualArenaConfig config = VirtualArenaConfig{usize{64} * 1024 * 1024, usize{64} * 1024, "area",
                                                                      MemTag::Area}) noexcept
        : arena_(config) {}

    AreaArena(const AreaArena&) = delete;
    AreaArena& operator=(const AreaArena&) = delete;

    [[nodiscard]] VirtualArena& arena() noexcept { return arena_; }
    [[nodiscard]] const VirtualArena& arena() const noexcept { return arena_; }

    [[nodiscard]] void* alloc_bytes(usize size, usize alignment = kDefaultAlign) noexcept {
        return arena_.alloc_bytes(size, alignment);
    }

    [[nodiscard]] ArenaMark mark() const noexcept { return arena_.mark(); }
    void rewind(ArenaMark saved) noexcept { arena_.rewind(saved); }
    void reset(bool decommit_excess = true) noexcept { arena_.reset(decommit_excess); }

    [[nodiscard]] usize used() const noexcept { return arena_.used(); }
    [[nodiscard]] usize committed() const noexcept { return arena_.committed(); }
    [[nodiscard]] usize reserved() const noexcept { return arena_.reserved(); }
    [[nodiscard]] bool owns(const void* ptr) const noexcept { return arena_.owns(ptr); }

private:
    VirtualArena arena_;
};

static_assert(IArena<AreaArena>, "AreaArena must model IArena");

// Tier-4b: O(1) generational freelist object pool returning 64-bit Handle<T>.
template <class T> class PoolArena {
public:
    using HandleType = Handle<T>;

    PoolArena() = default;
    explicit PoolArena(usize initial_capacity) {
        slots_.reserve(initial_capacity);
        free_list_.reserve(initial_capacity);
    }

    ~PoolArena() noexcept { clear(); }

    PoolArena(const PoolArena&) = delete;
    PoolArena& operator=(const PoolArena&) = delete;

    template <class... Args> [[nodiscard]] HandleType create(Args&&... args) {
        u32 idx = 0;
        if (!free_list_.empty()) {
            idx = free_list_.back();
            free_list_.pop_back();
        } else {
            idx = static_cast<u32>(slots_.size());
            slots_.emplace_back();
        }
        Slot& slot = slots_[idx];
        slot.value.emplace(std::forward<Args>(args)...);
        ++alive_count_;
        return HandleType{idx, slot.generation};
    }

    bool destroy(HandleType handle) noexcept {
        if (!handle.valid() || handle.index >= slots_.size()) return false;
        Slot& slot = slots_[handle.index];
        if (!slot.value.has_value() || slot.generation != handle.generation) return false;
        slot.value.reset();
        slot.generation = next_generation(slot.generation);
        free_list_.push_back(handle.index);
        --alive_count_;
        return true;
    }

    [[nodiscard]] T* get(HandleType handle) noexcept {
        if (!handle.valid() || handle.index >= slots_.size()) return nullptr;
        Slot& slot = slots_[handle.index];
        if (!slot.value.has_value() || slot.generation != handle.generation) return nullptr;
        return &(*slot.value);
    }

    [[nodiscard]] const T* get(HandleType handle) const noexcept {
        if (!handle.valid() || handle.index >= slots_.size()) return nullptr;
        const Slot& slot = slots_[handle.index];
        if (!slot.value.has_value() || slot.generation != handle.generation) return nullptr;
        return &(*slot.value);
    }

    [[nodiscard]] bool alive(HandleType handle) const noexcept { return get(handle) != nullptr; }
    [[nodiscard]] usize alive_count() const noexcept { return alive_count_; }
    [[nodiscard]] usize capacity() const noexcept { return slots_.size(); }

    void clear() noexcept {
        free_list_.clear();
        for (u32 i = 0; i < static_cast<u32>(slots_.size()); ++i) {
            Slot& slot = slots_[i];
            slot.value.reset();
            slot.generation = next_generation(slot.generation);
            free_list_.push_back(i);
        }
        alive_count_ = 0;
    }

private:
    struct Slot {
        Opt<T> value{};
        u32 generation = 1;
    };

    [[nodiscard]] static constexpr u32 next_generation(u32 gen) noexcept {
        return gen == std::numeric_limits<u32>::max() ? 1u : gen + 1u;
    }

    std::vector<Slot> slots_;
    std::vector<u32> free_list_;
    usize alive_count_ = 0;
};

// Tier-5: Engine-owned aligned heap boundary (backed by system | mimalloc | rpmalloc).
[[nodiscard]] void* engine_alloc(usize size, usize align = kDefaultAlign) noexcept;
void engine_free(void* ptr) noexcept;
void engine_purge_memory() noexcept;

} // namespace engine::core
