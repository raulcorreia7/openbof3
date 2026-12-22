#pragma once

#include <bof3/dialogue.hpp>
#include <bof3/domain/ui/dialogue_choices.hpp>
#include <bof3/domain/ui/dialogue_pagination.hpp>
#include <bof3/types.hpp>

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

    [[nodiscard]] static Mode mode(const DialogueFrame& frame) noexcept {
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

    void reset() noexcept {
        bound_ = false;
        node_.clear();
        selected_id_.clear();
        status_ = DialogueStatus::Empty;
        blocked_ = DialogueBlock::None;
        kind_ = DialogueNodeKind::None;
        page_ = 0;
    }

    // Reattaches to the runner's actual frame after start/resume/load. Presentable
    // frames start on their first page with the first available choice selected.
    [[nodiscard]] bool resume(const DialogueFrame& frame) {
        reset();
        if (!dialogue_menu::is_presentable(frame)) return false;
        bind(frame);
        return true;
    }

    [[nodiscard]] Step step(const DialogueFrame& frame, Input input) {
        sync(frame);
        Step out{.mode = mode(frame)};
        switch (out.mode) {
        case Mode::Closed:
            return out;
        case Mode::Blocked:
            if (input.cancel || input.confirm) finish(out, Action::Close);
            return out;
        case Mode::Ended:
            if (input.cancel) {
                finish(out, Action::Close);
                return out;
            }
            if (input.confirm) page_or(out, frame, Action::Close);
            return out;
        case Mode::Text:
            if (input.cancel) {
                finish(out, Action::Cancel);
                return out;
            }
            if (input.confirm) page_or(out, frame, Action::Advance);
            return out;
        case Mode::Choices:
            return step_choice(out, frame, input);
        }
        return out;
    }

    [[nodiscard]] PageView page(const DialogueFrame& frame) const noexcept {
        const usize requested = is_bound(frame) ? page_ : 0;
        const auto info = dialogue_menu::paginate_text(frame.text, requested, lines_per_page);
        return {
            .text = info.text,
            .page = info.index,
            .pages = info.count,
            .first = info.index == 0,
            .last = info.index + 1 >= info.count,
        };
    }

    [[nodiscard]] ChoiceView choices(const DialogueFrame& frame) const noexcept {
        const bool bound = is_bound(frame);
        const usize requested = bound ? page_ : 0;
        const auto info = dialogue_menu::paginate_text(frame.text, requested, lines_per_page);
        const auto slice = dialogue_menu::build_choice_slice(frame, selected_id_, bound, choices_per_page);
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

    [[nodiscard]] std::string_view selected_choice(const DialogueFrame& frame) const noexcept {
        const usize index = dialogue_menu::resolve_choice_index(frame, selected_id_, is_bound(frame));
        return index < frame.choices.size() ? frame.choices[index].id : std::string_view{};
    }

private:
    [[nodiscard]] bool is_bound(const DialogueFrame& frame) const noexcept {
        return bound_ && status_ == frame.status && blocked_ == frame.blocked && kind_ == frame.kind &&
               std::string_view(node_) == frame.node_id;
    }

    void bind(const DialogueFrame& frame) {
        bound_ = true;
        status_ = frame.status;
        blocked_ = frame.blocked;
        kind_ = frame.kind;
        if (std::string_view(node_) != frame.node_id) node_.assign(frame.node_id);
    }

    void sync(const DialogueFrame& frame) {
        if (!is_bound(frame)) {
            bind(frame);
            clear_progress();
        }
        const usize count = dialogue_menu::paginate_text(frame.text, 0, lines_per_page).count;
        if (page_ >= count) page_ = count - 1;
        if (frame.status != DialogueStatus::Active || frame.kind != DialogueNodeKind::Choice) selected_id_.clear();
    }

    void clear_progress() noexcept {
        page_ = 0;
        selected_id_.clear();
    }

    void finish(Step& out, Action action) noexcept {
        clear_progress();
        out.action = action;
    }

    void page_or(Step& out, const DialogueFrame& frame, Action final_action) noexcept {
        const auto info = dialogue_menu::paginate_text(frame.text, page_, lines_per_page);
        if (info.index + 1 < info.count) {
            page_ = info.index + 1;
            out.action = Action::Page;
            out.moved = true;
            return;
        }
        finish(out, final_action);
    }

    Step step_choice(Step& out, const DialogueFrame& frame, Input input) {
        out.has_choices = dialogue_menu::resolve_choice_index(frame, selected_id_, true) < frame.choices.size();
        if (input.cancel) {
            finish(out, Action::Cancel);
            return out;
        }

        const auto info = dialogue_menu::paginate_text(frame.text, page_, lines_per_page);
        if (info.index + 1 < info.count) {
            if (input.confirm) {
                page_ = info.index + 1;
                out.action = Action::Page;
                out.moved = true;
            }
            return out;
        }

        if (input.confirm) {
            const usize index = dialogue_menu::resolve_choice_index(frame, selected_id_, true);
            if (index < frame.choices.size()) {
                out.action = Action::Choose;
                out.choice_id = frame.choices[index].id;
                clear_progress();
            }
            return out;
        }
        if (input.up || input.down) {
            out.moved = dialogue_menu::advance_choice_selection(frame, selected_id_, !input.up);
        }
        return out;
    }

    std::string node_{};
    std::string selected_id_{};
    DialogueStatus status_{DialogueStatus::Empty};
    DialogueBlock blocked_{DialogueBlock::None};
    DialogueNodeKind kind_{DialogueNodeKind::None};
    usize page_{};
    bool bound_{};
};

} // namespace bof3
