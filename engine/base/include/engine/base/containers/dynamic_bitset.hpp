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
    static constexpr size_type npos = std::numeric_limits<size_type>::max();

    BitSet() = default;
    explicit BitSet(size_type bit_count, bool initial = false) { resize(bit_count, initial); }

    [[nodiscard]] bool empty() const noexcept { return bit_count_ == 0u; }
    [[nodiscard]] size_type size() const noexcept { return bit_count_; }
    [[nodiscard]] size_type capacity() const noexcept { return words_.capacity() * kWordBits; }
    [[nodiscard]] static constexpr size_type max_size() noexcept { return std::numeric_limits<size_type>::max(); }
    [[nodiscard]] size_type word_count() const noexcept { return words_.size(); }

    [[nodiscard]] bool test(size_type index) const noexcept {
        if (index >= bit_count_) return false;
        return ((words_[index / kWordBits] >> (index % kWordBits)) & u64{1}) != 0u;
    }

    [[nodiscard]] bool contains(size_type index) const noexcept { return test(index); }

    void set(size_type index, bool value = true) noexcept {
        assert(index < bit_count_);
        const u64 mask = u64{1} << (index % kWordBits);
        if (value) {
            words_[index / kWordBits] |= mask;
        } else {
            words_[index / kWordBits] &= ~mask;
        }
    }

    void set() noexcept {
        std::ranges::fill(words_, ~u64{0});
        mask_tail();
    }

    void reset(size_type index) noexcept {
        assert(index < bit_count_);
        words_[index / kWordBits] &= ~(u64{1} << (index % kWordBits));
    }

    void reset() noexcept { std::ranges::fill(words_, u64{0}); }

    void flip(size_type index) noexcept {
        assert(index < bit_count_);
        words_[index / kWordBits] ^= (u64{1} << (index % kWordBits));
    }

    void flip() noexcept {
        for (u64& w : words_) w = ~w;
        mask_tail();
    }

    void push_back(bool value) {
        const size_type idx = bit_count_;
        resize(bit_count_ + 1u, false);
        if (value) set(idx, true);
    }

    void resize(size_type new_count, bool value = false) {
        const size_type old_count = bit_count_;
        const size_type new_words = (new_count + kWordBits - 1u) / kWordBits;
        words_.resize(new_words, value ? ~u64{0} : u64{0});
        bit_count_ = new_count;
        if (value && new_count > old_count && old_count % kWordBits != 0u) {
            const size_type partial_word = old_count / kWordBits;
            const u64 fill_mask = ~((u64{1} << (old_count % kWordBits)) - u64{1});
            words_[partial_word] |= fill_mask;
        }
        mask_tail();
    }

    void clear() noexcept {
        words_.clear();
        bit_count_ = 0u;
    }

    [[nodiscard]] size_type count() const noexcept {
        size_type total = 0u;
        for (const u64 w : words_) {
            total += static_cast<size_type>(std::popcount(w));
        }
        return total;
    }

    [[nodiscard]] bool any() const noexcept {
        return std::ranges::any_of(words_, [](u64 w) noexcept { return w != 0u; });
    }

    [[nodiscard]] bool none() const noexcept { return !any(); }

    [[nodiscard]] bool all() const noexcept {
        if (bit_count_ == 0u) return true;
        const size_type full_words = bit_count_ / kWordBits;
        for (size_type i = 0u; i < full_words; ++i) {
            if (words_[i] != ~u64{0}) return false;
        }
        const size_type rem = bit_count_ % kWordBits;
        if (rem == 0u) return true;
        return words_[full_words] == ((u64{1} << rem) - u64{1});
    }

    [[nodiscard]] size_type find_first() const noexcept { return find_from(0u); }

    [[nodiscard]] size_type find_next(size_type prev_index) const noexcept {
        if (prev_index >= bit_count_ || prev_index + 1u >= bit_count_) return npos;
        return find_from(prev_index + 1u);
    }

    BitSet& operator&=(const BitSet& rhs) noexcept {
        const size_type n = std::min(words_.size(), rhs.words_.size());
        for (size_type i = 0u; i < n; ++i) words_[i] &= rhs.words_[i];
        for (size_type i = n; i < words_.size(); ++i) words_[i] = 0u;
        mask_tail();
        return *this;
    }

    BitSet& operator|=(const BitSet& rhs) noexcept {
        const size_type n = std::min(words_.size(), rhs.words_.size());
        for (size_type i = 0u; i < n; ++i) words_[i] |= rhs.words_[i];
        mask_tail();
        return *this;
    }

    BitSet& operator^=(const BitSet& rhs) noexcept {
        const size_type n = std::min(words_.size(), rhs.words_.size());
        for (size_type i = 0u; i < n; ++i) words_[i] ^= rhs.words_[i];
        mask_tail();
        return *this;
    }

    [[nodiscard]] BitSet operator~() const {
        BitSet out = *this;
        out.flip();
        return out;
    }

    [[nodiscard]] bool operator==(const BitSet& rhs) const noexcept {
        return bit_count_ == rhs.bit_count_ && words_ == rhs.words_;
    }

    class SetBitIterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = size_type;
        using difference_type = isize;

        SetBitIterator() = default;
        SetBitIterator(const BitSet* owner, size_type index) noexcept : owner_(owner), index_(index) {}

        [[nodiscard]] size_type operator*() const noexcept { return index_; }
        SetBitIterator& operator++() noexcept {
            index_ = owner_ ? owner_->find_next(index_) : npos;
            return *this;
        }
        SetBitIterator operator++(int) noexcept {
            SetBitIterator copy = *this;
            ++(*this);
            return copy;
        }
        [[nodiscard]] friend bool operator==(const SetBitIterator& a, const SetBitIterator& b) noexcept {
            return a.owner_ == b.owner_ && a.index_ == b.index_;
        }

    private:
        const BitSet* owner_ = nullptr;
        size_type index_ = npos;
    };

    using iterator = SetBitIterator;
    using const_iterator = SetBitIterator;

    // Iterates over indices of all set bits in ascending order.
    [[nodiscard]] const_iterator begin() const noexcept { return const_iterator{this, find_first()}; }
    [[nodiscard]] const_iterator end() const noexcept { return const_iterator{this, npos}; }
    [[nodiscard]] const_iterator cbegin() const noexcept { return begin(); }
    [[nodiscard]] const_iterator cend() const noexcept { return end(); }

private:
    [[nodiscard]] size_type find_from(size_type start) const noexcept {
        if (start >= bit_count_) return npos;
        size_type word_idx = start / kWordBits;
        const size_type bit_off = start % kWordBits;
        u64 word = words_[word_idx] & (~u64{0} << bit_off);
        while (word_idx < words_.size()) {
            if (word != 0u) {
                const size_type idx = word_idx * kWordBits + static_cast<size_type>(std::countr_zero(word));
                return idx < bit_count_ ? idx : npos;
            }
            ++word_idx;
            if (word_idx < words_.size()) {
                word = words_[word_idx];
            }
        }
        return npos;
    }

    void mask_tail() noexcept {
        const size_type rem = bit_count_ % kWordBits;
        if (rem != 0u && !words_.empty()) {
            words_.back() &= (u64{1} << rem) - u64{1};
        }
    }

    std::vector<u64> words_;
    size_type bit_count_ = 0u;
};

using DynamicBitSet = BitSet;
using DynamicBitset = BitSet;

} // namespace core
