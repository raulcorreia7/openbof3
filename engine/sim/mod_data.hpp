#pragma once

// Lightweight data contracts shared by the Luau host and mod option UIs:
// diagnostics and declared option rows, independent of the Luau VM and ECS headers.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace sim {

using core::i32;
using core::Str;
using core::u8;

struct LuauError {
    Str message;
};

enum class LuauOptionKind : u8 { Toggle, Integer, Slider, Choice, Action, Submenu, Section };

struct LuauOption {
    LuauOptionKind kind{};
    Str id;
    Str label;
    Str parent;
    Str visible_when;
    i32 equals = 1;
    i32 minimum = 0;
    i32 maximum = 1;
    i32 step = 1;
    i32 initial = 0;
    std::vector<Str> choices;

    [[nodiscard]] bool Page() const noexcept {
        return kind == LuauOptionKind::Submenu || kind == LuauOptionKind::Section;
    }

    [[nodiscard]] bool Editable() const noexcept { return !Page() && kind != LuauOptionKind::Action; }
};

} // namespace sim
