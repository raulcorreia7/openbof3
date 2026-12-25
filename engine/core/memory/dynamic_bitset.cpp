#include <engine/core/memory/dynamic_bitset.hpp>

#include <algorithm>
#include <bit>
#include <cassert>

namespace core {

BitSet::BitSet(size_type bit_count, bool initial) {
    resize(bit_count, initial);
}

bool BitSet::Test(size_type index) const noexcept {
    if (index >= m_bit_count) return false;
    return ((m_words[index / kWordBits] >> (index % kWordBits)) & u64{1}) != 0u;
}

void BitSet::Set(size_type index, bool value) noexcept {
    assert(index < m_bit_count);
    const u64 mask = u64{1} << (index % kWordBits);
    if (value) {
        m_words[index / kWordBits] |= mask;
    } else {
        m_words[index / kWordBits] &= ~mask;
    }
}

void BitSet::Set() noexcept {
    std::ranges::fill(m_words, ~u64{0});
    MaskTail();
}

void BitSet::Reset(size_type index) noexcept {
    assert(index < m_bit_count);
    m_words[index / kWordBits] &= ~(u64{1} << (index % kWordBits));
}

void BitSet::Reset() noexcept {
    std::ranges::fill(m_words, u64{0});
}

void BitSet::Flip(size_type index) noexcept {
    assert(index < m_bit_count);
    m_words[index / kWordBits] ^= (u64{1} << (index % kWordBits));
}

void BitSet::Flip() noexcept {
    for (u64& w : m_words) w = ~w;
    MaskTail();
}

void BitSet::push_back(bool value) {
    const size_type idx = m_bit_count;
    resize(m_bit_count + 1u, false);
    if (value) Set(idx, true);
}

void BitSet::resize(size_type new_count, bool value) {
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

void BitSet::clear() noexcept {
    m_words.clear();
    m_bit_count = 0u;
}

BitSet::size_type BitSet::Count() const noexcept {
    size_type total = 0u;
    for (const u64 w : m_words) {
        total += static_cast<size_type>(std::popcount(w));
    }
    return total;
}

bool BitSet::Any() const noexcept {
    return std::ranges::any_of(m_words, [](u64 w) noexcept { return w != 0u; });
}

bool BitSet::All() const noexcept {
    if (m_bit_count == 0u) return true;
    const size_type full_words = m_bit_count / kWordBits;
    for (size_type i = 0u; i < full_words; ++i) {
        if (m_words[i] != ~u64{0}) return false;
    }
    const size_type rem = m_bit_count % kWordBits;
    if (rem == 0u) return true;
    return m_words[full_words] == ((u64{1} << rem) - u64{1});
}

BitSet::size_type BitSet::FindNext(size_type prev_index) const noexcept {
    if (prev_index >= m_bit_count || prev_index + 1u >= m_bit_count) return kNpos;
    return FindFrom(prev_index + 1u);
}

BitSet& BitSet::operator&=(const BitSet& rhs) noexcept {
    const size_type n = std::min(m_words.size(), rhs.m_words.size());
    for (size_type i = 0u; i < n; ++i) m_words[i] &= rhs.m_words[i];
    for (size_type i = n; i < m_words.size(); ++i) m_words[i] = 0u;
    MaskTail();
    return *this;
}

BitSet& BitSet::operator|=(const BitSet& rhs) noexcept {
    const size_type n = std::min(m_words.size(), rhs.m_words.size());
    for (size_type i = 0u; i < n; ++i) m_words[i] |= rhs.m_words[i];
    MaskTail();
    return *this;
}

BitSet& BitSet::operator^=(const BitSet& rhs) noexcept {
    const size_type n = std::min(m_words.size(), rhs.m_words.size());
    for (size_type i = 0u; i < n; ++i) m_words[i] ^= rhs.m_words[i];
    MaskTail();
    return *this;
}

BitSet BitSet::operator~() const {
    BitSet out = *this;
    out.Flip();
    return out;
}

BitSet::size_type BitSet::FindFrom(size_type start) const noexcept {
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

void BitSet::MaskTail() noexcept {
    const size_type rem = m_bit_count % kWordBits;
    if (rem != 0u && !m_words.empty()) {
        m_words.back() &= (u64{1} << rem) - u64{1};
    }
}

} // namespace core
