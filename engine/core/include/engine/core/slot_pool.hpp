#pragma once

#include <engine/core/types.hpp>

#include <limits>
#include <type_traits>
#include <utility>
#include <vector>

namespace engine::core {

using namespace engine::types;

// O(1) generational freelist object pool returning 64-bit Handle<T>.
template <class T> class SlotPool {
public:
    using HandleType = Handle<T>;

    SlotPool() = default;
    explicit SlotPool(usize initial_capacity) {
        slots_.reserve(initial_capacity);
        free_list_.reserve(initial_capacity);
    }

    ~SlotPool() noexcept { clear(); }

    SlotPool(const SlotPool&) = delete;
    SlotPool& operator=(const SlotPool&) = delete;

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
        Slot* slot = find_slot(handle);
        if (!slot) return false;
        slot->value.reset();
        slot->generation = next_generation(slot->generation);
        free_list_.push_back(handle.index);
        --alive_count_;
        return true;
    }

    [[nodiscard]] T* get(HandleType handle) noexcept {
        Slot* slot = find_slot(handle);
        return slot ? &(*slot->value) : nullptr;
    }

    [[nodiscard]] const T* get(HandleType handle) const noexcept {
        const Slot* slot = find_slot(handle);
        return slot ? &(*slot->value) : nullptr;
    }

    [[nodiscard]] bool alive(HandleType handle) const noexcept { return find_slot(handle) != nullptr; }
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

    template <class Self>
    [[nodiscard]] auto find_slot(this Self& self, HandleType handle) noexcept
        -> std::conditional_t<std::is_const_v<Self>, const Slot*, Slot*> {
        if (!handle.valid() || handle.index >= self.slots_.size()) return nullptr;
        auto& slot = self.slots_[handle.index];
        if (!slot.value.has_value() || slot.generation != handle.generation) return nullptr;
        return &slot;
    }

    [[nodiscard]] static constexpr u32 next_generation(u32 gen) noexcept {
        return gen == std::numeric_limits<u32>::max() ? 1u : gen + 1u;
    }

    std::vector<Slot> slots_;
    std::vector<u32> free_list_;
    usize alive_count_ = 0;
};

template <class T> using PoolArena = SlotPool<T>;

} // namespace engine::core
