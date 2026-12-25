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

    [[nodiscard]] static Mode CurrentMode(const DialogueFrame& frame) noexcept {
        switch (frame.status) {
        case DialogueStatus::Blocked:
            return Mode::Blocked;
        case DialogueStatus::Ended:
            return frame.kind == DialogueNodeKind::End ? Mode::Ended : Mode::Closed;
        case DialogueStatus::Active:
            if (frame.kind == DialogueNodeKind::Line) return Mode::Text;
            if (frame.kind == DialogueNodeKind::Choice) return Mode::Choices;
            return Mode::Closed;
        default:
            return Mode::Closed;
        }
    }

    void Reset() noexcept {
        m_bound = false;
        m_node.clear();
        m_selected_id.clear();
        m_status = DialogueStatus::Empty;
        m_blocked = DialogueBlock::None;
        m_kind = DialogueNodeKind::None;
        m_page = 0;
    }

    // Reattaches to the runner's actual frame after start/resume/load. Presentable
    // frames start on their first page with the first available choice selected.
    [[nodiscard]] bool Resume(const DialogueFrame& frame) {
        Reset();
        if (!dialogue_menu::IsPresentable(frame)) return false;
        Bind(frame);
        return true;
    }

    [[nodiscard]] Step Advance(const DialogueFrame& frame, Input input) {
        Sync(frame);
        Step out{.mode = CurrentMode(frame)};
        switch (out.mode) {
        case Mode::Closed:
            return out;
        case Mode::Blocked:
            if (input.cancel || input.confirm) Finish(out, Action::Close);
            return out;
        case Mode::Ended:
            if (input.cancel) {
                Finish(out, Action::Close);
                return out;
            }
            if (input.confirm) PageOr(out, frame, Action::Close);
            return out;
        case Mode::Text:
            if (input.cancel) {
                Finish(out, Action::Cancel);
                return out;
            }
            if (input.confirm) PageOr(out, frame, Action::Advance);
            return out;
        case Mode::Choices:
            return StepChoice(out, frame, input);
        }
        return out;
    }

    [[nodiscard]] PageView Page(const DialogueFrame& frame) const noexcept {
        const usize requested = IsBound(frame) ? m_page : 0;
        const auto info = dialogue_menu::PaginateText(frame.text, requested, lines_per_page);
        return {
            .text = info.text,
            .page = info.index,
            .pages = info.count,
            .first = info.index == 0,
            .last = info.index + 1 >= info.count,
        };
    }

    [[nodiscard]] ChoiceView Choices(const DialogueFrame& frame) const noexcept {
        const bool bound = IsBound(frame);
        const usize requested = bound ? m_page : 0;
        const auto info = dialogue_menu::PaginateText(frame.text, requested, lines_per_page);
        const auto slice = dialogue_menu::BuildChoiceSlice(frame, m_selected_id, bound, choices_per_page);
        return {
            .items = slice.items,
            .first = slice.first,
            .selected = slice.selected,
            .page = slice.page,
            .pages = slice.pages,
            .open = info.index + 1 >= info.count && !frame.choices.empty(),
            .has_available = slice.has_available,
        };
    }

    [[nodiscard]] std::string_view SelectedChoice(const DialogueFrame& frame) const noexcept {
        const usize index = dialogue_menu::ResolveChoiceIndex(frame, m_selected_id, IsBound(frame));
        return index < frame.choices.size() ? frame.choices[index].id : std::string_view{};
    }

private:
    [[nodiscard]] bool IsBound(const DialogueFrame& frame) const noexcept {
        return m_bound && m_status == frame.status && m_blocked == frame.blocked && m_kind == frame.kind &&
               std::string_view(m_node) == frame.node_id;
    }

    void Bind(const DialogueFrame& frame) {
        m_bound = true;
        m_status = frame.status;
        m_blocked = frame.blocked;
        m_kind = frame.kind;
        if (std::string_view(m_node) != frame.node_id) m_node.assign(frame.node_id);
    }

    void Sync(const DialogueFrame& frame) {
        if (!IsBound(frame)) {
            Bind(frame);
            ClearProgress();
        }
        const usize count = dialogue_menu::PaginateText(frame.text, 0, lines_per_page).count;
        if (m_page >= count) m_page = count - 1;
        if (frame.status != DialogueStatus::Active || frame.kind != DialogueNodeKind::Choice) m_selected_id.clear();
    }

    void ClearProgress() noexcept {
        m_page = 0;
        m_selected_id.clear();
    }

    void Finish(Step& out, Action action) noexcept {
        ClearProgress();
        out.action = action;
    }

    void PageOr(Step& out, const DialogueFrame& frame, Action final_action) noexcept {
        const auto info = dialogue_menu::PaginateText(frame.text, m_page, lines_per_page);
        if (info.index + 1 < info.count) {
            m_page = info.index + 1;
            out.action = Action::Page;
            out.moved = true;
            return;
        }
        Finish(out, final_action);
    }

    Step StepChoice(Step& out, const DialogueFrame& frame, Input input) {
        out.has_choices = dialogue_menu::ResolveChoiceIndex(frame, m_selected_id, true) < frame.choices.size();
        if (input.cancel) {
            Finish(out, Action::Cancel);
            return out;
        }

        const auto info = dialogue_menu::PaginateText(frame.text, m_page, lines_per_page);
        if (info.index + 1 < info.count) {
            if (input.confirm) {
                m_page = info.index + 1;
                out.action = Action::Page;
                out.moved = true;
            }
            return out;
        }

        if (input.confirm) {
            const usize index = dialogue_menu::ResolveChoiceIndex(frame, m_selected_id, true);
            if (index < frame.choices.size()) {
                out.action = Action::Choose;
                out.choice_id = frame.choices[index].id;
                ClearProgress();
            }
            return out;
        }
        if (input.up || input.down) {
            out.moved = dialogue_menu::AdvanceChoiceSelection(frame, m_selected_id, !input.up);
        }
        return out;
    }

    std::string m_node{};
    std::string m_selected_id{};
    DialogueStatus m_status{DialogueStatus::Empty};
    DialogueBlock m_blocked{DialogueBlock::None};
    DialogueNodeKind m_kind{DialogueNodeKind::None};
    usize m_page{};
    bool m_bound{};
};

} // namespace bof3
