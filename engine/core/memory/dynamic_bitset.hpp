#pragma once

// Packed dynamic bitset backed by 64-bit words with fast popcount and bit-scan iteration.

#include <engine/core/types.hpp>

#include <iterator>
#include <limits>
#include <vector>

namespace core {

class BitSet {
public:
    using value_type = bool;
    using size_type = usize;
    using difference_type = isize;
    static constexpr size_type kWordBits = 64u;
    static constexpr size_type kNpos = std::numeric_limits<size_type>::max();

    BitSet() = default;
    explicit BitSet(size_type bit_count, bool initial = false);

    [[nodiscard]] bool empty() const noexcept { return m_bit_count == 0u; }
    [[nodiscard]] size_type size() const noexcept { return m_bit_count; }
    [[nodiscard]] size_type capacity() const noexcept { return m_words.capacity() * kWordBits; }
    [[nodiscard]] static constexpr size_type MaxSize() noexcept { return std::numeric_limits<size_type>::max(); }
    [[nodiscard]] size_type WordCount() const noexcept { return m_words.size(); }

    [[nodiscard]] bool Test(size_type index) const noexcept;
    [[nodiscard]] bool contains(size_type index) const noexcept { return Test(index); }

    void Set(size_type index, bool value = true) noexcept;
    void Set() noexcept;
    void Reset(size_type index) noexcept;
    void Reset() noexcept;
    void Flip(size_type index) noexcept;
    void Flip() noexcept;

    void push_back(bool value);
    void resize(size_type new_count, bool value = false);
    void clear() noexcept;

    [[nodiscard]] size_type Count() const noexcept;
    [[nodiscard]] bool Any() const noexcept;
    [[nodiscard]] bool None() const noexcept { return !Any(); }
    [[nodiscard]] bool All() const noexcept;

    [[nodiscard]] size_type FindFirst() const noexcept { return FindFrom(0u); }
    [[nodiscard]] size_type FindNext(size_type prev_index) const noexcept;

    BitSet& operator&=(const BitSet& rhs) noexcept;
    BitSet& operator|=(const BitSet& rhs) noexcept;
    BitSet& operator^=(const BitSet& rhs) noexcept;
    [[nodiscard]] BitSet operator~() const;
    [[nodiscard]] bool operator==(const BitSet& rhs) const noexcept {
        return m_bit_count == rhs.m_bit_count && m_words == rhs.m_words;
    }

    class SetBitIterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = size_type;
        using difference_type = isize;

        SetBitIterator() = default;
        SetBitIterator(const BitSet* owner, size_type index) noexcept : m_owner(owner), m_index(index) {}

        [[nodiscard]] size_type operator*() const noexcept { return m_index; }
        SetBitIterator& operator++() noexcept {
            m_index = m_owner ? m_owner->FindNext(m_index) : kNpos;
            return *this;
        }
        SetBitIterator operator++(int) noexcept {
            SetBitIterator copy = *this;
            ++(*this);
            return copy;
        }
        [[nodiscard]] friend bool operator==(const SetBitIterator& a, const SetBitIterator& b) noexcept {
            return a.m_owner == b.m_owner && a.m_index == b.m_index;
        }

    private:
        const BitSet* m_owner = nullptr;
        size_type m_index = kNpos;
    };

    using iterator = SetBitIterator;
    using const_iterator = SetBitIterator;

    // Iterates over indices of all set bits in ascending order.
    [[nodiscard]] const_iterator begin() const noexcept { return const_iterator{this, FindFirst()}; }
    [[nodiscard]] const_iterator end() const noexcept { return const_iterator{this, kNpos}; }
    [[nodiscard]] const_iterator cbegin() const noexcept { return begin(); }
    [[nodiscard]] const_iterator cend() const noexcept { return end(); }

private:
    [[nodiscard]] size_type FindFrom(size_type start) const noexcept;
    void MaskTail() noexcept;

    std::vector<u64> m_words;
    size_type m_bit_count = 0u;
};

using DynamicBitSet = BitSet;
using DynamicBitset = BitSet;

} // namespace core
