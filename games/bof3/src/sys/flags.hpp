#pragma once

#include <engine/core/types.hpp>

#include <vector>

namespace bof3 {
using namespace engine::types;

// Uncapped bit-addressed scenario flag store and script variables (SYS_TestFlag / Game_ScriptVar*).
struct FlagStore {
    std::vector<u64> words;
    std::vector<i32> script_vars;

    [[nodiscard]] bool test(u32 bit) const noexcept;
    void set(u32 bit);
    void clear(u32 bit) noexcept;
    void set_value(u32 bit, bool on);

    [[nodiscard]] i32 var(usize index) const noexcept;
    void set_var(usize index, i32 value);
};

} // namespace bof3
