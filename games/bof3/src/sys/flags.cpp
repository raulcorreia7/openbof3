#include "flags.hpp"

namespace bof3 {
namespace {

constexpr u32 kFlagWordShift = 6u;
constexpr u32 kFlagBitMask = 63u;

} // namespace

bool FlagStore::Test(u32 bit) const noexcept {
    const usize word = bit >> kFlagWordShift;
    if (word >= words.size()) return false;
    return (words[word] & (u64{1} << (bit & kFlagBitMask))) != 0u;
}

void FlagStore::Set(u32 bit) {
    const usize word = bit >> kFlagWordShift;
    if (word >= words.size()) words.resize(word + 1u, 0u);
    words[word] |= u64{1} << (bit & kFlagBitMask);
}

void FlagStore::clear(u32 bit) noexcept {
    const usize word = bit >> kFlagWordShift;
    if (word >= words.size()) return;
    words[word] &= ~(u64{1} << (bit & kFlagBitMask));
}

void FlagStore::SetValue(u32 bit, bool on) {
    if (on) {
        Set(bit);
    } else {
        clear(bit);
    }
}

i32 FlagStore::Var(usize index) const noexcept {
    return index < script_vars.size() ? script_vars[index] : 0;
}

void FlagStore::SetVar(usize index, i32 value) {
    if (index >= script_vars.size()) script_vars.resize(index + 1u, 0);
    script_vars[index] = value;
}

} // namespace bof3
