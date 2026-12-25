#pragma once

#include <bof3/systems/field/dialogue.hpp>
#include <bof3/assets/schema/types.hpp>

#include <algorithm>
#include <span>
#include <string>
#include <string_view>

namespace bof3::dialogue_menu {

struct ChoiceSlice {
    std::span<const DialogueChoiceView> items{};
    usize first{};
    usize selected{};
    usize page{};
    usize pages{};
    bool has_available{};
};

[[nodiscard]] inline bool HasAvailableChoice(std::span<const DialogueChoiceView> choices) noexcept {
    return std::ranges::any_of(
        choices, [](const DialogueChoiceView& choice) { return choice.state == DialogueChoiceState::Available; });
}

[[nodiscard]] inline usize ResolveChoiceIndex(const DialogueFrame& frame, std::string_view selected_id,
                                              bool use_selected) noexcept {
    const usize total = frame.choices.size();
    usize previous = total;
    if (use_selected && !selected_id.empty()) {
        for (usize i = 0; i < total; ++i) {
            if (frame.choices[i].id == selected_id) {
                previous = i;
                break;
            }
        }
        if (previous < total && frame.choices[previous].state == DialogueChoiceState::Available) return previous;
        if (previous < total) {
            for (usize offset = 1; offset < total; ++offset) {
                const usize index = (previous + offset) % total;
                if (frame.choices[index].state == DialogueChoiceState::Available) return index;
            }
            return total;
        }
    }
    for (usize i = 0; i < total; ++i) {
        if (frame.choices[i].state == DialogueChoiceState::Available) return i;
    }
    return total;
}

[[nodiscard]] inline ChoiceSlice BuildChoiceSlice(const DialogueFrame& frame, std::string_view selected_id,
                                                  bool use_selected, usize choices_per_page) noexcept {
    ChoiceSlice out{};
    out.has_available = HasAvailableChoice(frame.choices);
    const usize total = frame.choices.size();
    const usize selected = ResolveChoiceIndex(frame, selected_id, use_selected);
    out.selected = selected;
    if (total == 0) return out;

    usize first = 0;
    if (choices_per_page != 0 && selected < total) {
        first = (selected / choices_per_page) * choices_per_page;
    }
    const usize count = choices_per_page == 0 ? total - first : std::min(choices_per_page, total - first);
    out.first = first;
    out.items = frame.choices.subspan(first, count);
    out.pages = choices_per_page == 0 ? 1 : total / choices_per_page + (total % choices_per_page != 0 ? 1 : 0);
    out.page = choices_per_page == 0 ? 0 : first / choices_per_page;
    return out;
}

[[nodiscard]] inline bool AdvanceChoiceSelection(const DialogueFrame& frame, std::string& selected_id, bool forward) {
    const usize total = frame.choices.size();
    const usize current = ResolveChoiceIndex(frame, selected_id, true);
    if (current >= total) return false;
    for (usize offset = 1; offset <= total; ++offset) {
        const usize index = forward ? (current + offset) % total : (current + total - offset % total) % total;
        if (frame.choices[index].state != DialogueChoiceState::Available) continue;
        if (index == current) return false;
        selected_id.assign(frame.choices[index].id);
        return true;
    }
    return false;
}

} // namespace bof3::dialogue_menu
