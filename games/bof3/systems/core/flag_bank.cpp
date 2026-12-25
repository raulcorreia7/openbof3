#include <bof3/systems/core/flag_bank.hpp>

namespace bof3::core {

bool FlagBank::Test(u32 bit) const noexcept {
    const usize word = bit >> kWordShift;
    if (word >= m_words.size()) return false;
    return (m_words[word] & (u64{1} << (bit & kBitMask))) != 0u;
}

void FlagBank::Set(u32 bit) {
    const usize word = bit >> kWordShift;
    if (word >= m_words.size()) m_words.resize(word + 1u, 0u);
    m_words[word] |= u64{1} << (bit & kBitMask);
}

void FlagBank::Clear(u32 bit) noexcept {
    const usize word = bit >> kWordShift;
    if (word >= m_words.size()) return;
    m_words[word] &= ~(u64{1} << (bit & kBitMask));
}

void FlagBank::SetValue(u32 bit, bool on) {
    if (on) {
        Set(bit);
    } else {
        Clear(bit);
    }
}

void FlagBank::ClearAll() noexcept {
    m_words.clear();
    m_vars.clear();
}

i32 FlagBank::Var(usize index) const noexcept {
    return index < m_vars.size() ? m_vars[index] : 0;
}

void FlagBank::SetVar(usize index, i32 value) {
    if (index >= m_vars.size()) m_vars.resize(index + 1u, 0);
    m_vars[index] = value;
}

i32 FlagBank::IncVar(usize index, i32 delta) {
    if (index >= m_vars.size()) m_vars.resize(index + 1u, 0);
    m_vars[index] += delta;
    return m_vars[index];
}

void FlagBank::LoadWords(Span<const u64> words) {
    m_words.assign(words.begin(), words.end());
}

void FlagBank::LoadVars(Span<const i32> vars) {
    m_vars.assign(vars.begin(), vars.end());
}

} // namespace bof3::core
