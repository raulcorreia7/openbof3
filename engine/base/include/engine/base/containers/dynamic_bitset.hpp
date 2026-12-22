#pragma once

// Packed dynamic bitset backed by 64-bit words with fast popcount and bit-scan iteration.

#include <engine/base/types.hpp>

#include <algorithm>
#include <bit>
#include <cassert>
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
    explicit BitSet(size_type bit_count, bool initial = false) { resize(bit_count, initial); }

    [[nodiscard]] bool empty() const noexcept { return m_bit_count == 0u; }
    [[nodiscard]] size_type size() const noexcept { return m_bit_count; }
    [[nodiscard]] size_type capacity() const noexcept { return m_words.capacity() * kWordBits; }
    [[nodiscard]] static constexpr size_type MaxSize() noexcept { return std::numeric_limits<size_type>::max(); }
    [[nodiscard]] size_type WordCount() const noexcept { return m_words.size(); }

    [[nodiscard]] bool Test(size_type index) const noexcept {
        if (index >= m_bit_count) return false;
        return ((m_words[index / kWordBits] >> (index % kWordBits)) & u64{1}) != 0u;
    }

    [[nodiscard]] bool contains(size_type index) const noexcept { return Test(index); }

    void Set(size_type index, bool value = true) noexcept {
        assert(index < m_bit_count);
        const u64 mask = u64{1} << (index % kWordBits);
        if (value) {
            m_words[index / kWordBits] |= mask;
        } else {
            m_words[index / kWordBits] &= ~mask;
        }
    }

    void Set() noexcept {
        std::ranges::fill(m_words, ~u64{0});
        MaskTail();
    }

    void Reset(size_type index) noexcept {
        assert(index < m_bit_count);
        m_words[index / kWordBits] &= ~(u64{1} << (index % kWordBits));
    }

    void Reset() noexcept { std::ranges::fill(m_words, u64{0}); }

    void Flip(size_type index) noexcept {
        assert(index < m_bit_count);
        m_words[index / kWordBits] ^= (u64{1} << (index % kWordBits));
    }

    void Flip() noexcept {
        for (u64& w : m_words) w = ~w;
        MaskTail();
    }

    void push_back(bool value) {
        const size_type idx = m_bit_count;
        resize(m_bit_count + 1u, false);
        if (value) Set(idx, true);
    }

    void resize(size_type new_count, bool value = false) {
        const size_type old_count = m_bit_count;
        const size_type new_words = (new_count + kWordBits - 1u) / kWordBits;
        m_words.resize(new_words, value ? ~u64{0} : u64{0});
        m_bit_count = new_count;
        if (value && new_count > old_count && old_count % kWordBits != 0u) {
            const size_type partial_word = old_count / kWordBits;
            const u64 fill_mask = ~((u64{1} << (old_count % kWordBits)) - u64{1});
            m_words[partial_word] |= fill_mask;
        }
        MaskTail();
    }

    void clear() noexcept {
        m_words.clear();
        m_bit_count = 0u;
    }

    [[nodiscard]] size_type Count() const noexcept {
        size_type total = 0u;
        for (const u64 w : m_words) {
            total += static_cast<size_type>(std::popcount(w));
        }
        return total;
    }

    [[nodiscard]] bool Any() const noexcept {
        return std::ranges::any_of(m_words, [](u64 w) noexcept { return w != 0u; });
    }

    [[nodiscard]] bool None() const noexcept { return !Any(); }

    [[nodiscard]] bool All() const noexcept {
        if (m_bit_count == 0u) return true;
        const size_type full_words = m_bit_count / kWordBits;
        for (size_type i = 0u; i < full_words; ++i) {
            if (m_words[i] != ~u64{0}) return false;
        }
        const size_type rem = m_bit_count % kWordBits;
        if (rem == 0u) return true;
        return m_words[full_words] == ((u64{1} << rem) - u64{1});
    }

    [[nodiscard]] size_type FindFirst() const noexcept { return FindFrom(0u); }

    [[nodiscard]] size_type FindNext(size_type prev_index) const noexcept {
        if (prev_index >= m_bit_count || prev_index + 1u >= m_bit_count) return kNpos;
        return FindFrom(prev_index + 1u);
    }

    BitSet& operator&=(const BitSet& rhs) noexcept {
        const size_type n = std::min(m_words.size(), rhs.m_words.size());
        for (size_type i = 0u; i < n; ++i) m_words[i] &= rhs.m_words[i];
        for (size_type i = n; i < m_words.size(); ++i) m_words[i] = 0u;
        MaskTail();
        return *this;
    }

    BitSet& operator|=(const BitSet& rhs) noexcept {
        const size_type n = std::min(m_words.size(), rhs.m_words.size());
        for (size_type i = 0u; i < n; ++i) m_words[i] |= rhs.m_words[i];
        MaskTail();
        return *this;
    }

    BitSet& operator^=(const BitSet& rhs) noexcept {
        const size_type n = std::min(m_words.size(), rhs.m_words.size());
        for (size_type i = 0u; i < n; ++i) m_words[i] ^= rhs.m_words[i];
        MaskTail();
        return *this;
    }

    [[nodiscard]] BitSet operator~() const {
        BitSet out = *this;
        out.Flip();
        return out;
    }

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
    [[nodiscard]] size_type FindFrom(size_type start) const noexcept {
        if (start >= m_bit_count) return kNpos;
        size_type word_idx = start / kWordBits;
        const size_type bit_off = start % kWordBits;
        u64 word = m_words[word_idx] & (~u64{0} << bit_off);
        while (word_idx < m_words.size()) {
            if (word != 0u) {
                const size_type idx = word_idx * kWordBits + static_cast<size_type>(std::countr_zero(word));
                return idx < m_bit_count ? idx : kNpos;
            }
            ++word_idx;
            if (word_idx < m_words.size()) {
                word = m_words[word_idx];
            }
        }
        return kNpos;
    }

    void MaskTail() noexcept {
        const size_type rem = m_bit_count % kWordBits;
        if (rem != 0u && !m_words.empty()) {
            m_words.back() &= (u64{1} << rem) - u64{1};
        }
    }

    std::vector<u64> m_words;
    size_type m_bit_count = 0u;
};

using DynamicBitSet = BitSet;
using DynamicBitset = BitSet;

} // namespace core
