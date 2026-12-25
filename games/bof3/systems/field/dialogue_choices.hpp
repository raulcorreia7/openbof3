#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/dialogue.hpp>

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

[[nodiscard]] bool HasAvailableChoice(std::span<const DialogueChoiceView> choices) noexcept;
[[nodiscard]] usize ResolveChoiceIndex(const DialogueFrame& frame, std::string_view selected_id,
                                       bool use_selected) noexcept;
[[nodiscard]] ChoiceSlice BuildChoiceSlice(const DialogueFrame& frame, std::string_view selected_id, bool use_selected,
                                           usize choices_per_page) noexcept;
[[nodiscard]] bool AdvanceChoiceSelection(const DialogueFrame& frame, std::string& selected_id, bool forward);

} // namespace bof3::dialogue_menu
