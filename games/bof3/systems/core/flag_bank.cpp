#include <bof3/systems/core/flag_bank.hpp>

namespace bof3::core {

bool Flags::Test(u32 bit) const noexcept {
    return m_bits.Test(bit);
}

void Flags::Set(u32 bit) {
    if (bit >= m_bits.size()) m_bits.resize(static_cast<usize>(bit) + 1u, false);
    m_bits.Set(bit, true);
    const usize word = bit >> kWordShift;
    if (word >= m_words.size()) m_words.resize(word + 1u, 0u);
    m_words[word] |= u64{1} << (bit & kBitMask);
}

void Flags::Clear(u32 bit) noexcept {
    if (bit < m_bits.size()) m_bits.Reset(bit);
    const usize word = bit >> kWordShift;
    if (word < m_words.size()) m_words[word] &= ~(u64{1} << (bit & kBitMask));
}

void Flags::SetValue(u32 bit, bool on) {
    if (on) {
        Set(bit);
    } else {
        Clear(bit);
    }
}

void Flags::ClearAll() noexcept {
    m_bits.clear();
    m_words.clear();
    m_vars.clear();
}

i32 Flags::Var(usize index) const noexcept {
    return index < m_vars.size() ? m_vars[index] : 0;
}

void Flags::SetVar(usize index, i32 value) {
    if (index >= m_vars.size()) m_vars.resize(index + 1u, 0);
    m_vars[index] = value;
}

i32 Flags::IncVar(usize index, i32 delta) {
    if (index >= m_vars.size()) m_vars.resize(index + 1u, 0);
    m_vars[index] += delta;
    return m_vars[index];
}

void Flags::LoadWords(Span<const u64> words) {
    constexpr usize kBitsPerWord = 64u;
    m_words.assign(words.begin(), words.end());
    m_bits.clear();
    m_bits.resize(words.size() * kBitsPerWord, false);
    for (usize w = 0u; w < words.size(); ++w) {
        u64 v = words[w];
        while (v != 0u) {
            const u32 tz = static_cast<u32>(std::countr_zero(v));
            m_bits.Set(w * kBitsPerWord + tz, true);
            v &= v - 1u;
        }
    }
}

void Flags::LoadVars(Span<const i32> vars) {
    m_vars.assign(vars.begin(), vars.end());
}

} // namespace bof3::core
