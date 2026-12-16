#include <bof3/session.hpp>

#include "console/bus/console.h"
#include "session_menu.h"

#include <algorithm>
#include <array>

namespace {
using bof3::NameEditor;
using bof3::TitleChoice;

ChoiceView project(const TitleChoice& choice) {
    // The title overlay uses 255 for the locked New Game cursor. It reuses this on camp exit.
    ChoiceView view{};
    view.has_save = choice.has_save;
    view.cursor = static_cast<unsigned char>(choice.has_save ? choice.new_game : 255);
    view.top = static_cast<unsigned char>(choice.top);
    view.bottom = static_cast<unsigned char>(choice.bottom);
    view.slide = static_cast<unsigned char>(choice.slide_ticks * 16);
    view.step = static_cast<unsigned char>(3 + static_cast<unsigned>(choice.phase));
    return view;
}

int sound(NameEditor::Cue event) {
    constexpr std::array sounds{-1, 0, 1, 3, 5, 6, 7};
    return sounds[static_cast<std::size_t>(event)];
}
} // namespace

ChoiceView session_choice_begin(unsigned packed) {
    const auto& controls = *psx::ActiveConsole()->controls;
    const auto notice = controls.begin_choice(*controls.choice, static_cast<TitleChoice::Card>((packed >> 8) & 255),
                                              static_cast<TitleChoice::Card>(packed & 15));
    auto view = project(*controls.choice);
    view.no_card = notice == TitleChoice::Notice::NoCard;
    view.no_space = notice == TitleChoice::Notice::NoSpace;
    return view;
}

ChoiceView session_choice_step(int enabled, int vertical, int accept, int window_idle) {
    const auto& controls = *psx::ActiveConsole()->controls;
    const auto result = controls.choose(*controls.choice, {enabled != 0, vertical != 0, accept != 0, window_idle != 0});
    auto view = project(*controls.choice);
    view.moved = result.moved;
    view.confirmed = result.confirmed;
    view.finished = result.destination != TitleChoice::Destination::Wait;
    view.new_game = result.destination == TitleChoice::Destination::NewGame;
    return view;
}

void session_name_reset(const unsigned char* text, unsigned length) {
    const auto& controls = *psx::ActiveConsole()->controls;
    controls.reset_name(*controls.editor, {text, length});
}

NameView session_name_step(NameButtons buttons, const unsigned char* grid, unsigned rows, unsigned columns,
                           unsigned char* text, unsigned char* saved, unsigned length) {
    const auto& controls = *psx::ActiveConsole()->controls;
    auto& editor = *controls.editor;
    const NameEditor::Input input{buttons.up != 0,    buttons.down != 0,   buttons.left != 0,
                                  buttons.right != 0, buttons.choose != 0, buttons.next != 0,
                                  buttons.back != 0,  buttons.erase != 0,  buttons.start != 0};
    // Commands in the original grid span the last two columns.
    const auto result = controls.edit_name(editor, {{grid, rows * columns}, columns, 2}, {saved, length}, input);
    if (editor.draft.size() == length) {
        std::ranges::copy(editor.draft, text);
        if (result.confirmed) std::ranges::copy(editor.draft, saved);
    }
    return {static_cast<unsigned char>(editor.row),
            static_cast<unsigned char>(editor.column),
            static_cast<unsigned char>(editor.slot),
            sound(result.movement),
            sound(result.selection),
            sound(result.edit),
            result.changed,
            result.quit,
            result.press_start,
            result.confirmed};
}
