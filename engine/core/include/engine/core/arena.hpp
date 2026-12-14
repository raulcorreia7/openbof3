#pragma once

// Normative C++23 5-tier engine memory arena contract:
//   1. VirtualArena        : OS VM reserve + on-demand 64 KiB commit (contiguous growth, zero relocation)
//   2. ScratchGuard        : dual thread-local scratch arena with conflict avoidance
//   3. FrameArena          : double-buffered ping-pong A/B frame allocator
//   4. AreaArena / PoolArena<T> : scoped resettable area arena & O(1) generational handle pool
//   5. engine_alloc / engine_free : engine-owned aligned heap boundary

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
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

enum class MemTag : u16 {
    General = 0,
    Strings,
    Scratch,
    Frame,
    Area,
    Pool,
    Jobs,
};

[[nodiscard]] constexpr bool is_power_of_two(usize value) noexcept {
    return value != 0 && (value & (value - 1)) == 0;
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

class LinearArena {
public:
    struct Mark {
        usize offset = 0;
    };

    LinearArena() noexcept = default;

    LinearArena(byte* base, usize capacity) noexcept : base_(base), capacity_(capacity), offset_(0) {}

    explicit LinearArena(MutByteSpan storage) noexcept
        : base_(storage.data()), capacity_(storage.size()), offset_(0) {}

    ~LinearArena() noexcept {
        if (base_ != nullptr && capacity_ > 0) {
            asan_unpoison_region(base_, capacity_);
        }
    }

    LinearArena(const LinearArena&) = delete;
    LinearArena& operator=(const LinearArena&) = delete;

    [[nodiscard]] void* alloc_bytes(usize size, usize alignment = kDefaultAlign) noexcept {
        if (base_ == nullptr || !is_power_of_two(alignment)) return nullptr;
        const uptr base_addr = reinterpret_cast<uptr>(base_);
        const uptr cur_addr = base_addr + offset_;
        const uptr mask = static_cast<uptr>(alignment - 1);
        if (cur_addr > std::numeric_limits<uptr>::max() - mask) return nullptr;
        const uptr aligned_addr = (cur_addr + mask) & ~mask;
        const usize aligned_offset = static_cast<usize>(aligned_addr - base_addr);
        if (aligned_offset > capacity_ || size > capacity_ - aligned_offset) return nullptr;
        byte* const ptr = base_ + aligned_offset;
        asan_unpoison_region(ptr, size);
        offset_ = aligned_offset + size;
        if (offset_ > high_water_) high_water_ = offset_;
        return ptr;
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* alloc(usize count = 1) noexcept {
        if (count == 0) return nullptr;
        if (count > std::numeric_limits<usize>::max() / sizeof(T)) return nullptr;
        return static_cast<T*>(alloc_bytes(count * sizeof(T), alignof(T)));
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] MutSpan<T> alloc_span(usize count) noexcept {
        if (count == 0) return {};
        T* ptr = alloc<T>(count);
        return ptr ? MutSpan<T>{ptr, count} : MutSpan<T>{};
    }

    // Copies UTF-8 bytes into arena with trailing NUL so result is a zero-copy ZStrView.
    [[nodiscard]] ZStrView dup_string(StrView text) noexcept {
        if (text.size() == std::numeric_limits<usize>::max()) return {};
        c8* dst = alloc<c8>(text.size() + 1);
        if (dst == nullptr) return {};
        if (!text.empty()) std::memcpy(dst, text.data(), text.size());
        dst[text.size()] = '\0';
        return ZStrView{dst, text.size()};
    }

    [[nodiscard]] Mark mark() const noexcept { return Mark{offset_}; }

    void rewind(Mark saved) noexcept {
        if (saved.offset < offset_) {
            if (base_ != nullptr) {
                asan_poison_region(base_ + saved.offset, offset_ - saved.offset);
            }
            offset_ = saved.offset;
        }
    }

    void reset() noexcept {
        if (base_ != nullptr && offset_ > 0) {
            asan_poison_region(base_, offset_);
        }
        offset_ = 0;
    }

    [[nodiscard]] usize used() const noexcept { return offset_; }
    [[nodiscard]] usize capacity() const noexcept { return capacity_; }
    [[nodiscard]] usize remaining() const noexcept { return capacity_ - offset_; }
    [[nodiscard]] usize high_water() const noexcept { return high_water_; }

protected:
    byte* base_ = nullptr;
    usize capacity_ = 0;
    usize offset_ = 0;
    usize high_water_ = 0;
};

class ArenaScope {
public:
    explicit ArenaScope(LinearArena& arena) noexcept : arena_(arena), mark_(arena.mark()) {}
    ~ArenaScope() noexcept { arena_.rewind(mark_); }

    ArenaScope(const ArenaScope&) = delete;
    ArenaScope& operator=(const ArenaScope&) = delete;

private:
    LinearArena& arena_;
    LinearArena::Mark mark_;
};

// Platform-backed growable virtual-memory arena contract.
// Reserves a large contiguous VA range (e.g. 256 MiB - 4 GiB) and commits 64 KiB pages on demand,
// guaranteeing zero pointer relocation as allocations grow.
struct VirtualArenaConfig {
    usize reserve_bytes = usize{256} * 1024 * 1024;
    usize commit_granularity = usize{64} * 1024;
    cstr debug_name = "arena";
    MemTag tag = MemTag::General;
};

class IVirtualArena {
public:
    virtual ~IVirtualArena() = default;
    [[nodiscard]] virtual void* alloc_bytes(usize size, usize alignment = kDefaultAlign) noexcept = 0;
    [[nodiscard]] virtual LinearArena::Mark mark() const noexcept = 0;
    virtual void rewind(LinearArena::Mark saved) noexcept = 0;
    virtual void reset(bool decommit_excess = false) noexcept = 0;
    [[nodiscard]] virtual usize used() const noexcept = 0;
    [[nodiscard]] virtual usize committed() const noexcept = 0;
    [[nodiscard]] virtual usize reserved() const noexcept = 0;

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* alloc(usize count = 1) noexcept {
        if (count == 0) return nullptr;
        if (count > std::numeric_limits<usize>::max() / sizeof(T)) return nullptr;
        return static_cast<T*>(alloc_bytes(count * sizeof(T), alignof(T)));
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] MutSpan<T> alloc_span(usize count) noexcept {
        if (count == 0) return {};
        T* ptr = alloc<T>(count);
        return ptr ? MutSpan<T>{ptr, count} : MutSpan<T>{};
    }

    [[nodiscard]] ZStrView dup_string(StrView text) noexcept {
        if (text.size() == std::numeric_limits<usize>::max()) return {};
        c8* dst = alloc<c8>(text.size() + 1);
        if (dst == nullptr) return {};
        if (!text.empty()) std::memcpy(dst, text.data(), text.size());
        dst[text.size()] = '\0';
        return ZStrView{dst, text.size()};
    }
};

// Connects any LinearArena or IVirtualArena to C++23 std::pmr containers (ArenaVec, ArenaStr, pmr maps).
class ArenaMemoryResource final : public std::pmr::memory_resource {
public:
    explicit ArenaMemoryResource(LinearArena& arena,
                                 std::pmr::memory_resource* overflow = std::pmr::null_memory_resource()) noexcept
        : linear_(&arena), virtual_(nullptr), overflow_(overflow) {}

    explicit ArenaMemoryResource(IVirtualArena& arena,
                                 std::pmr::memory_resource* overflow = std::pmr::null_memory_resource()) noexcept
        : linear_(nullptr), virtual_(&arena), overflow_(overflow) {}

protected:
    void* do_allocate(usize bytes, usize alignment) override {
        const usize effective_align = alignment < kDefaultAlign ? kDefaultAlign : alignment;
        void* ptr = linear_ != nullptr ? linear_->alloc_bytes(bytes, effective_align)
                                       : virtual_->alloc_bytes(bytes, effective_align);
        if (ptr != nullptr) return ptr;
        return overflow_->allocate(bytes, alignment);
    }

    void do_deallocate(void*, usize, usize) override {
        // Bulk-freed on arena rewind/reset.
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == &other;
    }

private:
    LinearArena* linear_;
    IVirtualArena* virtual_;
    std::pmr::memory_resource* overflow_;
};

template <class T>
using ArenaVec = std::pmr::vector<T>;

// Concrete Tier-1 virtual-memory linear arena.
class VirtualArena final : public IVirtualArena {
public:
    explicit VirtualArena(VirtualArenaConfig config = {}) noexcept;
    ~VirtualArena() noexcept override;

    VirtualArena(const VirtualArena&) = delete;
    VirtualArena& operator=(const VirtualArena&) = delete;

    VirtualArena(VirtualArena&& other) noexcept;
    VirtualArena& operator=(VirtualArena&& other) noexcept;

    [[nodiscard]] void* alloc_bytes(usize size, usize alignment = kDefaultAlign) noexcept override;
    [[nodiscard]] LinearArena::Mark mark() const noexcept override { return LinearArena::Mark{offset_}; }
    void rewind(LinearArena::Mark saved) noexcept override;
    void reset(bool decommit_excess = false) noexcept override;

    [[nodiscard]] usize used() const noexcept override { return offset_; }
    [[nodiscard]] usize committed() const noexcept override { return committed_; }
    [[nodiscard]] usize reserved() const noexcept override { return reserved_; }
    [[nodiscard]] usize high_water() const noexcept { return high_water_; }
    [[nodiscard]] cstr debug_name() const noexcept { return debug_name_; }
    [[nodiscard]] MemTag tag() const noexcept { return tag_; }

private:
    byte* base_ = nullptr;
    usize reserved_ = 0;
    usize committed_ = 0;
    usize commit_granularity_ = usize{64} * 1024;
    usize offset_ = 0;
    usize high_water_ = 0;
    cstr debug_name_ = "arena";
    MemTag tag_ = MemTag::General;
};

// Tier-2: Dual thread-local scratch arena guard (zero aliasing with caller-owned conflict arenas).
class ScratchGuard {
public:
    explicit ScratchGuard(IVirtualArena& arena) noexcept : arena_(&arena), mark_(arena.mark()) {}
    ~ScratchGuard() noexcept {
        if (arena_ != nullptr) arena_->rewind(mark_);
    }

    ScratchGuard(const ScratchGuard&) = delete;
    ScratchGuard& operator=(const ScratchGuard&) = delete;
    ScratchGuard(ScratchGuard&& other) noexcept
        : arena_(std::exchange(other.arena_, nullptr)), mark_(other.mark_) {}

    [[nodiscard]] IVirtualArena& arena() noexcept { return *arena_; }

private:
    IVirtualArena* arena_;
    LinearArena::Mark mark_;
};

// Acquires a thread-local scratch arena guaranteed not to alias any arena in `conflicts`.
[[nodiscard]] ScratchGuard acquire_scratch(Span<const IVirtualArena*> conflicts = {}) noexcept;

// Tier-3: Double-buffered ping-pong frame arena (A/B).
class FrameArena {
public:
    explicit FrameArena(usize reserve_per_buffer = usize{32} * 1024 * 1024,
                        usize commit_granularity = usize{64} * 1024) noexcept;

    FrameArena(const FrameArena&) = delete;
    FrameArena& operator=(const FrameArena&) = delete;

    [[nodiscard]] IVirtualArena& current() noexcept { return buffers_[active_]; }
    [[nodiscard]] const IVirtualArena& current() const noexcept { return buffers_[active_]; }
    [[nodiscard]] IVirtualArena& previous() noexcept { return buffers_[1 - active_]; }
    [[nodiscard]] const IVirtualArena& previous() const noexcept { return buffers_[1 - active_]; }

    void swap(bool decommit_excess = false) noexcept;

    [[nodiscard]] u64 frame_index() const noexcept { return frame_index_; }

private:
    std::array<VirtualArena, 2> buffers_;
    usize active_ = 0;
    u64 frame_index_ = 0;
};

[[nodiscard]] FrameArena& global_frame_arena() noexcept;
[[nodiscard]] IVirtualArena& current_frame_arena() noexcept;

// Tier-4a: Scoped resettable area arena.
class AreaArena {
public:
    explicit AreaArena(VirtualArenaConfig config = VirtualArenaConfig{
                           usize{64} * 1024 * 1024, usize{64} * 1024, "area", MemTag::Area}) noexcept
        : arena_(config) {}

    AreaArena(const AreaArena&) = delete;
    AreaArena& operator=(const AreaArena&) = delete;

    [[nodiscard]] VirtualArena& arena() noexcept { return arena_; }
    [[nodiscard]] const VirtualArena& arena() const noexcept { return arena_; }

    [[nodiscard]] void* alloc_bytes(usize size, usize alignment = kDefaultAlign) noexcept {
        return arena_.alloc_bytes(size, alignment);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] T* alloc(usize count = 1) noexcept {
        return arena_.alloc<T>(count);
    }

    template <class T>
        requires std::is_trivially_destructible_v<T>
    [[nodiscard]] MutSpan<T> alloc_span(usize count) noexcept {
        return arena_.alloc_span<T>(count);
    }

    [[nodiscard]] ZStrView dup_string(StrView text) noexcept { return arena_.dup_string(text); }
    [[nodiscard]] LinearArena::Mark mark() const noexcept { return arena_.mark(); }
    void rewind(LinearArena::Mark saved) noexcept { arena_.rewind(saved); }
    void reset(bool decommit_excess = true) noexcept { arena_.reset(decommit_excess); }

    [[nodiscard]] usize used() const noexcept { return arena_.used(); }
    [[nodiscard]] usize committed() const noexcept { return arena_.committed(); }
    [[nodiscard]] usize reserved() const noexcept { return arena_.reserved(); }

private:
    VirtualArena arena_;
};

// Tier-4b: O(1) generational freelist object pool returning 64-bit Handle<T>.
template <class T>
class PoolArena {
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

    template <class... Args>
    [[nodiscard]] HandleType create(Args&&... args) {
        u32 idx = 0;
        if (!free_list_.empty()) {
            idx = free_list_.back();
            free_list_.pop_back();
        } else {
            idx = static_cast<u32>(slots_.size());
            slots_.emplace_back();
        }
        Slot& slot = slots_[idx];
        std::construct_at(slot.ptr(), std::forward<Args>(args)...);
        slot.occupied = true;
        ++alive_count_;
        return HandleType{idx, slot.generation};
    }

    bool destroy(HandleType handle) noexcept {
        if (!handle.valid() || handle.index >= slots_.size()) return false;
        Slot& slot = slots_[handle.index];
        if (!slot.occupied || slot.generation != handle.generation) return false;
        std::destroy_at(slot.ptr());
        slot.occupied = false;
        slot.generation = next_generation(slot.generation);
        free_list_.push_back(handle.index);
        --alive_count_;
        return true;
    }

    [[nodiscard]] T* get(HandleType handle) noexcept {
        if (!handle.valid() || handle.index >= slots_.size()) return nullptr;
        Slot& slot = slots_[handle.index];
        if (!slot.occupied || slot.generation != handle.generation) return nullptr;
        return slot.ptr();
    }

    [[nodiscard]] const T* get(HandleType handle) const noexcept {
        if (!handle.valid() || handle.index >= slots_.size()) return nullptr;
        const Slot& slot = slots_[handle.index];
        if (!slot.occupied || slot.generation != handle.generation) return nullptr;
        return slot.ptr();
    }

    [[nodiscard]] bool alive(HandleType handle) const noexcept { return get(handle) != nullptr; }
    [[nodiscard]] usize alive_count() const noexcept { return alive_count_; }
    [[nodiscard]] usize capacity() const noexcept { return slots_.size(); }

    void clear() noexcept {
        free_list_.clear();
        for (u32 i = 0; i < static_cast<u32>(slots_.size()); ++i) {
            Slot& slot = slots_[i];
            if (slot.occupied) {
                std::destroy_at(slot.ptr());
                slot.occupied = false;
            }
            slot.generation = next_generation(slot.generation);
            free_list_.push_back(i);
        }
        alive_count_ = 0;
    }

private:
    struct Slot {
        alignas(T) std::array<byte, sizeof(T)> storage{};
        u32 generation = 1;
        bool occupied = false;

        [[nodiscard]] T* ptr() noexcept { return std::launder(reinterpret_cast<T*>(storage.data())); }
        [[nodiscard]] const T* ptr() const noexcept {
            return std::launder(reinterpret_cast<const T*>(storage.data()));
        }
    };

    [[nodiscard]] static constexpr u32 next_generation(u32 gen) noexcept {
        return gen == std::numeric_limits<u32>::max() ? 1u : gen + 1u;
    }

    std::vector<Slot> slots_;
    std::vector<u32> free_list_;
    usize alive_count_ = 0;
};

// Tier-5: Engine-owned aligned heap boundary.
[[nodiscard]] void* engine_alloc(usize size, usize align = kDefaultAlign) noexcept;
void engine_free(void* ptr) noexcept;

} // namespace engine::core
