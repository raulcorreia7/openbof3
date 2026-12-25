#pragma once

#include <engine/core/math.hpp>

#include <vector>

namespace bof3 {
using namespace core;

// Uncapped bit-addressed scenario flag store and script variables (SYS_TestFlag / Game_ScriptVar*).
struct FlagStore {
    std::vector<u64> words;
    std::vector<i32> script_vars;

    [[nodiscard]] bool Test(u32 bit) const noexcept;
    void Set(u32 bit);
    void clear(u32 bit) noexcept;
    void SetValue(u32 bit, bool on);

    [[nodiscard]] i32 Var(usize index) const noexcept;
    void SetVar(usize index, i32 value);
};

} // namespace bof3
