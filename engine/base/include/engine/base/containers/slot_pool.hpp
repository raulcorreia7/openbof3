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
        m_slots.reserve(initial_capacity);
        m_free_list.reserve(initial_capacity);
    }

    ~SlotPool() noexcept { clear(); }

    SlotPool(const SlotPool&) = delete;
    SlotPool& operator=(const SlotPool&) = delete;
    SlotPool(SlotPool&&) noexcept = default;
    SlotPool& operator=(SlotPool&&) noexcept = default;

    template <class... Args> [[nodiscard]] HandleType Create(Args&&... args) {
        return emplace(std::forward<Args>(args)...);
    }

    template <class... Args> [[nodiscard]] HandleType emplace(Args&&... args) {
        u32 idx = 0;
        if (!m_free_list.empty()) {
            idx = m_free_list.back();
            m_free_list.pop_back();
        } else {
            idx = static_cast<u32>(m_slots.size());
            m_slots.emplace_back();
        }
        Slot& slot = m_slots[idx];
        slot.value.emplace(std::forward<Args>(args)...);
        ++m_alive_count;
        return HandleType{idx, slot.generation};
    }

    bool destroy(HandleType handle) noexcept { return erase(handle); }

    bool erase(HandleType handle) noexcept {
        Slot* slot = FindSlot(handle);
        if (!slot) return false;
        slot->value.reset();
        slot->generation = NextGeneration(slot->generation);
        m_free_list.push_back(handle.index);
        --m_alive_count;
        return true;
    }

    [[nodiscard]] T* get(HandleType handle) noexcept { return find(handle); }
    [[nodiscard]] const T* get(HandleType handle) const noexcept { return find(handle); }

    [[nodiscard]] T* find(HandleType handle) noexcept {
        Slot* slot = FindSlot(handle);
        return slot ? &(*slot->value) : nullptr;
    }

    [[nodiscard]] const T* find(HandleType handle) const noexcept {
        const Slot* slot = FindSlot(handle);
        return slot ? &(*slot->value) : nullptr;
    }

    [[nodiscard]] bool Alive(HandleType handle) const noexcept { return contains(handle); }
    [[nodiscard]] bool contains(HandleType handle) const noexcept { return FindSlot(handle) != nullptr; }

    [[nodiscard]] usize AliveCount() const noexcept { return m_alive_count; }
    [[nodiscard]] size_type size() const noexcept { return m_alive_count; }
    [[nodiscard]] bool empty() const noexcept { return m_alive_count == 0u; }
    [[nodiscard]] size_type capacity() const noexcept { return m_slots.size(); }
    [[nodiscard]] static constexpr size_type MaxSize() noexcept { return std::numeric_limits<u32>::max(); }

    void clear() noexcept {
        m_free_list.clear();
        for (u32 i = 0; i < static_cast<u32>(m_slots.size()); ++i) {
            Slot& slot = m_slots[i];
            slot.value.reset();
            slot.generation = NextGeneration(slot.generation);
            m_free_list.push_back(i);
        }
        m_alive_count = 0;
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
        Iterator(SlotVec* slots, usize index) noexcept : m_slots(slots), m_index(index) { AdvanceToLive(); }

        [[nodiscard]] reference operator*() const noexcept { return *(*m_slots)[m_index].value; }
        [[nodiscard]] pointer operator->() const noexcept { return &(*(*m_slots)[m_index].value); }

        Iterator& operator++() noexcept {
            ++m_index;
            AdvanceToLive();
            return *this;
        }
        Iterator operator++(int) noexcept {
            Iterator copy = *this;
            ++(*this);
            return copy;
        }

        [[nodiscard]] friend bool operator==(const Iterator& a, const Iterator& b) noexcept {
            return a.m_slots == b.m_slots && a.m_index == b.m_index;
        }

    private:
        void AdvanceToLive() noexcept {
            while (m_slots != nullptr && m_index < m_slots->size() && !(*m_slots)[m_index].value.has_value()) {
                ++m_index;
            }
        }

        SlotVec* m_slots = nullptr;
        usize m_index = 0u;
    };

public:
    using iterator = Iterator<false>;
    using const_iterator = Iterator<true>;

    [[nodiscard]] iterator begin() noexcept { return iterator{&m_slots, 0u}; }
    [[nodiscard]] iterator end() noexcept { return iterator{&m_slots, m_slots.size()}; }
    [[nodiscard]] const_iterator begin() const noexcept { return const_iterator{&m_slots, 0u}; }
    [[nodiscard]] const_iterator end() const noexcept { return const_iterator{&m_slots, m_slots.size()}; }
    [[nodiscard]] const_iterator cbegin() const noexcept { return begin(); }
    [[nodiscard]] const_iterator cend() const noexcept { return end(); }

private:
    template <class Self>
    [[nodiscard]] auto FindSlot(this Self& self, HandleType handle) noexcept
        -> std::conditional_t<std::is_const_v<Self>, const Slot*, Slot*> {
        if (!handle.Valid() || handle.index >= self.m_slots.size()) return nullptr;
        auto& slot = self.m_slots[handle.index];
        if (!slot.value.has_value() || slot.generation != handle.generation) return nullptr;
        return &slot;
    }

    [[nodiscard]] static constexpr u32 NextGeneration(u32 gen) noexcept {
        return gen == std::numeric_limits<u32>::max() ? 1u : gen + 1u;
    }

    std::vector<Slot> m_slots;
    std::vector<u32> m_free_list;
    usize m_alive_count = 0;
};

template <class T> using PoolArena = SlotPool<T>;

} // namespace core
