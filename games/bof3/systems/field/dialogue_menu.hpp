#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/dialogue.hpp>
#include <bof3/systems/field/dialogue_choices.hpp>
#include <bof3/systems/field/dialogue_pagination.hpp>

#include <span>
#include <string>
#include <string_view>

namespace bof3 {

// Presentation controller over a DialogueRunner frame. Story position, guards
// and world writes stay in the runner; this owns only page and choice progress.
// Every call reads the supplied frame, so no frame span or string_view is kept.
struct DialogueMenu {
    enum class Mode : u8 { Closed, Text, Choices, Ended, Blocked };
    enum class Action : u8 { Wait, Page, Advance, Choose, Cancel, Close };

    struct Input {
        bool confirm{};
        bool cancel{};
        bool up{};
        bool down{};
    };

    struct Step {
        Action action{Action::Wait};
        Mode mode{Mode::Closed};
        // Stable id from the supplied frame for Action::Choose; borrows it for this call.
        std::string_view choice_id{};
        bool moved{};
        bool has_choices{};
    };

    struct PageView {
        std::string_view text{};
        usize page{};
        usize pages{1};
        bool first{};
        bool last{};
    };

    struct ChoiceView {
        std::span<const DialogueChoiceView> items{};
        usize first{};
        usize selected{};
        usize page{};
        usize pages{};
        bool open{};
        bool has_available{};
    };

    // Maximum lines per text page and choices per window; zero means explicit
    // page feeds only or no choice paging.
    usize lines_per_page{3};
    usize choices_per_page{8};

    [[nodiscard]] static Mode CurrentMode(const DialogueFrame& frame) noexcept;
    void Reset() noexcept;
    [[nodiscard]] bool Resume(const DialogueFrame& frame);
    [[nodiscard]] Step Advance(const DialogueFrame& frame, Input input);
    [[nodiscard]] PageView Page(const DialogueFrame& frame) const noexcept;
    [[nodiscard]] ChoiceView Choices(const DialogueFrame& frame) const noexcept;
    [[nodiscard]] std::string_view SelectedChoice(const DialogueFrame& frame) const noexcept;

private:
    [[nodiscard]] bool IsBound(const DialogueFrame& frame) const noexcept;
    void Bind(const DialogueFrame& frame);
    void Sync(const DialogueFrame& frame);
    void ClearProgress() noexcept;
    void Finish(Step& out, Action action) noexcept;
    void PageOr(Step& out, const DialogueFrame& frame, Action final_action) noexcept;
    Step StepChoice(Step& out, const DialogueFrame& frame, Input input);

    std::string m_node{};
    std::string m_selected_id{};
    DialogueStatus m_status{DialogueStatus::Empty};
    DialogueBlock m_blocked{DialogueBlock::None};
    DialogueNodeKind m_kind{DialogueNodeKind::None};
    usize m_page{};
    bool m_bound{};
};

} // namespace bof3
