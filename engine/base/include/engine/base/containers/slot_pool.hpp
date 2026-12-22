#pragma once

// O(1) generational freelist object pool returning 64-bit Handle<T> with STL container contract.

#include <engine/base/types.hpp>

#include <iterator>
#include <limits>
#include <type_traits>
#include <utility>
#include <vector>

namespace core {

template <class T> class SlotPool {
public:
    using HandleType = Handle<T>;
    using value_type = T;
    using key_type = HandleType;
    using size_type = usize;
    using difference_type = isize;

    SlotPool() = default;
    explicit SlotPool(usize initial_capacity) {
        slots_.reserve(initial_capacity);
        free_list_.reserve(initial_capacity);
    }

    ~SlotPool() noexcept { clear(); }

    SlotPool(const SlotPool&) = delete;
    SlotPool& operator=(const SlotPool&) = delete;
    SlotPool(SlotPool&&) noexcept = default;
    SlotPool& operator=(SlotPool&&) noexcept = default;

    template <class... Args> [[nodiscard]] HandleType create(Args&&... args) {
        return emplace(std::forward<Args>(args)...);
    }

    template <class... Args> [[nodiscard]] HandleType emplace(Args&&... args) {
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

    bool destroy(HandleType handle) noexcept { return erase(handle); }

    bool erase(HandleType handle) noexcept {
        Slot* slot = find_slot(handle);
        if (!slot) return false;
        slot->value.reset();
        slot->generation = next_generation(slot->generation);
        free_list_.push_back(handle.index);
        --alive_count_;
        return true;
    }

    [[nodiscard]] T* get(HandleType handle) noexcept { return find(handle); }
    [[nodiscard]] const T* get(HandleType handle) const noexcept { return find(handle); }

    [[nodiscard]] T* find(HandleType handle) noexcept {
        Slot* slot = find_slot(handle);
        return slot ? &(*slot->value) : nullptr;
    }

    [[nodiscard]] const T* find(HandleType handle) const noexcept {
        const Slot* slot = find_slot(handle);
        return slot ? &(*slot->value) : nullptr;
    }

    [[nodiscard]] bool alive(HandleType handle) const noexcept { return contains(handle); }
    [[nodiscard]] bool contains(HandleType handle) const noexcept { return find_slot(handle) != nullptr; }

    [[nodiscard]] usize alive_count() const noexcept { return alive_count_; }
    [[nodiscard]] size_type size() const noexcept { return alive_count_; }
    [[nodiscard]] bool empty() const noexcept { return alive_count_ == 0u; }
    [[nodiscard]] size_type capacity() const noexcept { return slots_.size(); }
    [[nodiscard]] static constexpr size_type max_size() noexcept { return std::numeric_limits<u32>::max(); }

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

    template <bool IsConst> class Iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = std::conditional_t<IsConst, const T, T>;
        using difference_type = isize;
        using pointer = value_type*;
        using reference = value_type&;
        using SlotVec = std::conditional_t<IsConst, const std::vector<Slot>, std::vector<Slot>>;

        Iterator() = default;
        Iterator(SlotVec* slots, usize index) noexcept : slots_(slots), index_(index) { advance_to_live(); }

        [[nodiscard]] reference operator*() const noexcept { return *(*slots_)[index_].value; }
        [[nodiscard]] pointer operator->() const noexcept { return &(*(*slots_)[index_].value); }

        Iterator& operator++() noexcept {
            ++index_;
            advance_to_live();
            return *this;
        }
        Iterator operator++(int) noexcept {
            Iterator copy = *this;
            ++(*this);
            return copy;
        }

        [[nodiscard]] friend bool operator==(const Iterator& a, const Iterator& b) noexcept {
            return a.slots_ == b.slots_ && a.index_ == b.index_;
        }

    private:
        void advance_to_live() noexcept {
            while (slots_ != nullptr && index_ < slots_->size() && !(*slots_)[index_].value.has_value()) {
                ++index_;
            }
        }

        SlotVec* slots_ = nullptr;
        usize index_ = 0u;
    };

public:
    using iterator = Iterator<false>;
    using const_iterator = Iterator<true>;

    [[nodiscard]] iterator begin() noexcept { return iterator{&slots_, 0u}; }
    [[nodiscard]] iterator end() noexcept { return iterator{&slots_, slots_.size()}; }
    [[nodiscard]] const_iterator begin() const noexcept { return const_iterator{&slots_, 0u}; }
    [[nodiscard]] const_iterator end() const noexcept { return const_iterator{&slots_, slots_.size()}; }
    [[nodiscard]] const_iterator cbegin() const noexcept { return begin(); }
    [[nodiscard]] const_iterator cend() const noexcept { return end(); }

private:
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

} // namespace core
