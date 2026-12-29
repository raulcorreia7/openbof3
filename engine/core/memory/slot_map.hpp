#pragma once

// Generational slot map providing O(1) insert, lookup, and swap-and-pop erase
// over dense contiguous storage with ABA-safe 64-bit handles.

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <cassert>
#include <limits>
#include <utility>
#include <vector>

namespace core::memory {

template <class Tag = void> struct SlotHandle {
    static constexpr u32 kInvalidIndex = std::numeric_limits<u32>::max();

    u32 index = kInvalidIndex;
    u32 generation = 0u;

    [[nodiscard]] constexpr bool Valid() const noexcept { return index != kInvalidIndex; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return Valid(); }
    [[nodiscard]] constexpr u64 Raw() const noexcept { return (u64{generation} << 32u) | u64{index}; }
    [[nodiscard]] static constexpr SlotHandle FromRaw(u64 raw) noexcept {
        return SlotHandle{static_cast<u32>(raw & 0xFFFFFFFFULL), static_cast<u32>(raw >> 32u)};
    }
    [[nodiscard]] constexpr auto operator<=>(const SlotHandle&) const noexcept = default;
};

template <class T, class Tag = void> class SlotMap {
public:
    using Handle = SlotHandle<Tag>;

    SlotMap() = default;

    void Reserve(usize capacity) {
        m_slots.reserve(capacity);
        m_dense.reserve(capacity);
        m_dense_to_slot.reserve(capacity);
    }

    template <class... Args> [[nodiscard]] Handle Emplace(Args&&... args) {
        u32 slot_idx = 0u;
        if (m_free_head != Handle::kInvalidIndex) {
            slot_idx = m_free_head;
            m_free_head = m_slots[slot_idx].index_or_next;
        } else {
            assert(m_slots.size() < static_cast<usize>(Handle::kInvalidIndex));
            slot_idx = static_cast<u32>(m_slots.size());
            m_slots.push_back(Slot{});
        }
        Slot& slot = m_slots[slot_idx];
        slot.index_or_next = static_cast<u32>(m_dense.size());
        slot.generation |= kAliveBit;
        m_dense.emplace_back(std::forward<Args>(args)...);
        m_dense_to_slot.push_back(slot_idx);
        return Handle{slot_idx, slot.generation & kGenMask};
    }

    [[nodiscard]] Handle Insert(const T& value) { return Emplace(value); }
    [[nodiscard]] Handle Insert(T&& value) { return Emplace(std::move(value)); }

    [[nodiscard]] bool Contains(Handle handle) const noexcept {
        if (!handle.Valid() || handle.index >= m_slots.size()) return false;
        return m_slots[handle.index].generation == (handle.generation | kAliveBit);
    }

    [[nodiscard]] T* Find(Handle handle) noexcept {
        if (!Contains(handle)) return nullptr;
        return &m_dense[m_slots[handle.index].index_or_next];
    }

    [[nodiscard]] const T* Find(Handle handle) const noexcept {
        if (!Contains(handle)) return nullptr;
        return &m_dense[m_slots[handle.index].index_or_next];
    }

    bool Erase(Handle handle) noexcept {
        if (!Contains(handle)) return false;
        Slot& slot = m_slots[handle.index];
        const u32 removed_dense = slot.index_or_next;
        const u32 last_dense = static_cast<u32>(m_dense.size() - 1u);
        if (removed_dense != last_dense) {
            m_dense[removed_dense] = std::move(m_dense[last_dense]);
            const u32 moved_slot = m_dense_to_slot[last_dense];
            m_dense_to_slot[removed_dense] = moved_slot;
            m_slots[moved_slot].index_or_next = removed_dense;
        }
        m_dense.pop_back();
        m_dense_to_slot.pop_back();
        // Skip generation 0 on wrap so default-constructed handles stay invalid; clears kAliveBit.
        u32 next_gen = (slot.generation & kGenMask) + 1u;
        if (next_gen > kGenMask) next_gen = 1u;
        slot.generation = next_gen;
        slot.index_or_next = m_free_head;
        m_free_head = handle.index;
        return true;
    }

    void Clear() noexcept {
        m_dense.clear();
        m_dense_to_slot.clear();
        m_free_head = Handle::kInvalidIndex;
        for (u32 i = static_cast<u32>(m_slots.size()); i > 0u; --i) {
            Slot& slot = m_slots[i - 1u];
            if ((slot.generation & kAliveBit) != 0u) {
                u32 next_gen = (slot.generation & kGenMask) + 1u;
                if (next_gen > kGenMask) next_gen = 1u;
                slot.generation = next_gen;
            }
            slot.index_or_next = m_free_head;
            m_free_head = i - 1u;
        }
    }

    [[nodiscard]] Handle HandleAtDense(usize dense_index) const noexcept {
        assert(dense_index < m_dense_to_slot.size());
        const u32 slot_idx = m_dense_to_slot[dense_index];
        return Handle{slot_idx, m_slots[slot_idx].generation & kGenMask};
    }

    [[nodiscard]] Span<const T> Values() const noexcept { return Span<const T>{m_dense.data(), m_dense.size()}; }
    [[nodiscard]] MutSpan<T> Values() noexcept { return MutSpan<T>{m_dense.data(), m_dense.size()}; }
    [[nodiscard]] usize Size() const noexcept { return m_dense.size(); }
    [[nodiscard]] bool Empty() const noexcept { return m_dense.empty(); }

    [[nodiscard]] auto begin() noexcept { return m_dense.begin(); }
    [[nodiscard]] auto end() noexcept { return m_dense.end(); }
    [[nodiscard]] auto begin() const noexcept { return m_dense.begin(); }
    [[nodiscard]] auto end() const noexcept { return m_dense.end(); }
    [[nodiscard]] usize size() const noexcept { return m_dense.size(); }
    [[nodiscard]] bool empty() const noexcept { return m_dense.empty(); }

private:
    static constexpr u32 kAliveBit = 0x8000'0000u;
    static constexpr u32 kGenMask = 0x7FFF'FFFFu;

    struct Slot {
        u32 index_or_next = Handle::kInvalidIndex;
        u32 generation = 1u; // bit 31 = alive, bits [0..30] = generation in [1..kGenMask]
    };
    static_assert(sizeof(Slot) == 8u);

    std::vector<Slot> m_slots{};
    std::vector<T> m_dense{};
    std::vector<u32> m_dense_to_slot{};
    u32 m_free_head = Handle::kInvalidIndex;
};

} // namespace core::memory
