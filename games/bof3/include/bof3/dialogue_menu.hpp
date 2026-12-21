#pragma once

#include <bof3/dialogue.hpp>
#include <bof3/types.hpp>

#include <algorithm>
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
        if (!presentable(frame)) return false;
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
        const TextPages info = text_pages(frame.text, requested, lines_per_page);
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
        const TextPages info = text_pages(frame.text, requested, lines_per_page);
        ChoiceView out;
        out.open = info.index + 1 >= info.count && !frame.choices.empty();
        out.has_available = false;
        for (const auto& choice : frame.choices) {
            if (choice.state == DialogueChoiceState::Available) {
                out.has_available = true;
                break;
            }
        }

        const usize total = frame.choices.size();
        const usize selected = choice_index(frame, bound);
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

    [[nodiscard]] std::string_view selected_choice(const DialogueFrame& frame) const noexcept {
        const usize index = choice_index(frame, is_bound(frame));
        return index < frame.choices.size() ? frame.choices[index].id : std::string_view{};
    }

private:
    struct TextPages {
        std::string_view text{};
        usize index{};
        usize count{1};
    };

    static constexpr usize content_end(std::string_view text) noexcept {
        usize end = text.size();
        while (end != 0 && (text[end - 1] == '\n' || text[end - 1] == '\f')) --end;
        return end;
    }

    static TextPages text_pages(std::string_view text, usize requested, usize lines_per_page) noexcept {
        const usize end = content_end(text);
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

    [[nodiscard]] static bool presentable(const DialogueFrame& frame) noexcept {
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
            page_ = 0;
            selected_id_.clear();
        }
        const usize count = text_pages(frame.text, 0, lines_per_page).count;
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
        const TextPages info = text_pages(frame.text, page_, lines_per_page);
        if (info.index + 1 < info.count) {
            page_ = info.index + 1;
            out.action = Action::Page;
            out.moved = true;
            return;
        }
        finish(out, final_action);
    }

    Step step_choice(Step& out, const DialogueFrame& frame, Input input) {
        out.has_choices = choice_index(frame, true) < frame.choices.size();
        if (input.cancel) {
            finish(out, Action::Cancel);
            return out;
        }

        const TextPages info = text_pages(frame.text, page_, lines_per_page);
        if (info.index + 1 < info.count) {
            if (input.confirm) {
                page_ = info.index + 1;
                out.action = Action::Page;
                out.moved = true;
            }
            return out;
        }

        if (input.confirm) {
            const usize index = choice_index(frame, true);
            if (index < frame.choices.size()) {
                out.action = Action::Choose;
                out.choice_id = frame.choices[index].id;
                clear_progress();
            }
            return out;
        }
        if (input.up || input.down) {
            out.moved = move_choice(frame, !input.up);
        }
        return out;
    }

    [[nodiscard]] usize choice_index(const DialogueFrame& frame, bool use_selected) const noexcept {
        const usize total = frame.choices.size();
        usize previous = total;
        if (use_selected && !selected_id_.empty()) {
            for (usize i = 0; i < total; ++i) {
                if (frame.choices[i].id == std::string_view(selected_id_)) {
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

    bool move_choice(const DialogueFrame& frame, bool forward) {
        const usize total = frame.choices.size();
        const usize current = choice_index(frame, true);
        if (current >= total) return false;
        for (usize offset = 1; offset <= total; ++offset) {
            const usize index = forward ? (current + offset) % total : (current + total - offset % total) % total;
            if (frame.choices[index].state != DialogueChoiceState::Available) continue;
            if (index == current) return false;
            selected_id_.assign(frame.choices[index].id);
            return true;
        }
        return false;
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
