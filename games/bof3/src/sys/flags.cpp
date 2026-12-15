#include "flags.hpp"

namespace bof3 {

bool FlagStore::test(u32 bit) const noexcept {
    const usize word = bit >> 6u;
    if (word >= words.size()) return false;
    return (words[word] & (u64{1} << (bit & 63u))) != 0u;
}

void FlagStore::set(u32 bit) {
    const usize word = bit >> 6u;
    if (word >= words.size()) words.resize(word + 1u, 0u);
    words[word] |= u64{1} << (bit & 63u);
}

void FlagStore::clear(u32 bit) noexcept {
    const usize word = bit >> 6u;
    if (word >= words.size()) return;
    words[word] &= ~(u64{1} << (bit & 63u));
}

void FlagStore::set_value(u32 bit, bool on) {
    if (on) {
        set(bit);
    } else {
        clear(bit);
    }
}

i32 FlagStore::var(usize index) const noexcept {
    return index < script_vars.size() ? script_vars[index] : 0;
}

void FlagStore::set_var(usize index, i32 value) {
    if (index >= script_vars.size()) script_vars.resize(index + 1u, 0);
    script_vars[index] = value;
}

} // namespace bof3
