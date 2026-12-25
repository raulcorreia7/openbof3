#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/dialogue.hpp>

#include <string_view>

namespace bof3::dialogue_menu {

[[nodiscard]] inline bool IsPresentable(const DialogueFrame& frame) noexcept {
    switch (frame.status) {
    case DialogueStatus::Blocked:
        return true;
    case DialogueStatus::Ended:
        return frame.kind == DialogueNodeKind::End;
    case DialogueStatus::Active:
        return frame.kind == DialogueNodeKind::Line || frame.kind == DialogueNodeKind::Choice;
    default:
        return false;
    }
}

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

[[nodiscard]] inline TextPages PaginateText(std::string_view text, usize requested, usize lines_per_page) noexcept {
    const usize end = ContentEnd(text);
    if (end == 0) return {.text = {}, .index = 0, .count = 1};

    usize page = 0;
    usize start = 0;
    usize lines = 1;
    std::string_view slice{};
    std::string_view last{};
    for (usize i = 0; i < end; ++i) {
        const char ch = text[i];
        const bool feed = ch == '\f';
        const bool wrap = ch == '\n' && lines_per_page != 0 && lines >= lines_per_page;
        if (feed && i == start) {
            start = i + 1;
            lines = 1;
            continue;
        }
        if (!feed && !wrap) {
            if (ch == '\n') ++lines;
            continue;
        }

        const std::string_view current = text.substr(start, i - start);
        last = current;
        if (page == requested) slice = current;
        ++page;
        start = i + 1;
        lines = 1;
    }

    const std::string_view current = text.substr(start, end - start);
    last = current;
    if (page == requested) slice = current;
    const usize count = page + 1;
    const usize index = requested < count ? requested : count - 1;
    return {.text = index == requested ? slice : last, .index = index, .count = count};
}

} // namespace bof3::dialogue_menu
