#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/dialogue.hpp>

#include <string_view>

namespace bof3::dialogue_menu {

[[nodiscard]] bool IsPresentable(const DialogueFrame& frame) noexcept;

struct TextPages {
    std::string_view text{};
    usize index{};
    usize count{1};
};

[[nodiscard]] constexpr usize ContentEnd(std::string_view text) noexcept {
    usize end = text.size();
    while (end != 0 && (text[end - 1] == '\n' || text[end - 1] == '\f')) --end;
    return end;
}

[[nodiscard]] TextPages PaginateText(std::string_view text, usize requested, usize lines_per_page) noexcept;

} // namespace bof3::dialogue_menu
