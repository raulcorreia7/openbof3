#include <bof3/session_controls.hpp>
#include <bof3/types.hpp>

#include "console/bus/console.h"
#include "entry.hpp"
#include "session_diary.h"
#include "session_menu.h"

#include <algorithm>
#include <array>

using bof3::usize;

namespace {
using bof3::NameEditor;
using bof3::TitleChoice;

ChoiceView project(const TitleChoice& choice) {
    // The title overlay uses 255 for the locked New Game cursor. It reuses this on camp exit.
    ChoiceView view{};
    view.has_save = choice.has_save;
    view.cursor = static_cast<bof3::u8>(choice.has_save ? choice.new_game : 255);
    view.top = static_cast<bof3::u8>(choice.top);
    view.bottom = static_cast<bof3::u8>(choice.bottom);
    view.slide = static_cast<bof3::u8>(choice.slide_ticks * 16);
    view.step = static_cast<bof3::u8>(3 + static_cast<bof3::u32>(choice.phase));
    return view;
}

bof3::i32 sound(NameEditor::Cue event) {
    constexpr std::array sounds{-1, 0, 1, 3, 5, 6, 7};
    return sounds[static_cast<usize>(event)];
}
} // namespace

const bof3::DiaryMenu& session_diary() {
    return *psx::ActiveConsole()->controls->menu.diary;
}

const bof3::ContinueMenu& session_continue() {
    return *psx::ActiveConsole()->controls->menu.load;
}

ChoiceView session_choice_begin(bof3::u32 packed) {
    const auto& controls = psx::ActiveConsole()->controls->menu;
    const auto notice = controls.begin_choice(*controls.choice, static_cast<TitleChoice::Card>((packed >> 8) & 255),
                                              static_cast<TitleChoice::Card>(packed & 15));
    auto view = project(*controls.choice);
    view.no_card = notice == TitleChoice::Notice::NoCard;
    view.no_space = notice == TitleChoice::Notice::NoSpace;
    return view;
}

ChoiceView session_choice_step(bof3::i32 enabled, bof3::i32 vertical, bof3::i32 accept, bof3::i32 window_idle) {
    const auto& controls = psx::ActiveConsole()->controls->menu;
    const auto result = controls.choose(*controls.choice, {enabled != 0, vertical != 0, accept != 0, window_idle != 0});
    auto view = project(*controls.choice);
    view.moved = result.moved;
    view.confirmed = result.confirmed;
    view.finished = result.destination != TitleChoice::Destination::Wait;
    view.new_game = result.destination == TitleChoice::Destination::NewGame;
    return view;
}

ExitPath session_leave_start(bof3::i32 idle, const ExitRoster* roster) {
    const auto& controls = psx::ActiveConsole()->controls->menu;
    const bof3::StartingRoster rows{
        {roster->rolls, roster->members}, {roster->bonuses, roster->members * roster->row_size}, roster->row_size};
    const auto next = controls.leave_menu(*controls.choice, idle != 0, rows, roster->draw, roster->rebuild);
    if (next == TitleChoice::Destination::Wait) return EXIT_WAIT;
    return next == TitleChoice::Destination::NewGame ? EXIT_CONFIG : EXIT_RESUME;
}

void session_name_reset(const bof3::u8* text, bof3::u32 length) {
    const auto& controls = psx::ActiveConsole()->controls->menu;
    controls.reset_name(*controls.editor, {text, length});
}

NameView session_name_step(NameButtons buttons, const bof3::u8* grid, bof3::u32 rows, bof3::u32 columns, bof3::u8* text,
                           bof3::u8* saved, bof3::u32 length) {
    const auto& controls = psx::ActiveConsole()->controls->menu;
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
    return {static_cast<bof3::u8>(editor.row),
            static_cast<bof3::u8>(editor.column),
            static_cast<bof3::u8>(editor.slot),
            sound(result.movement),
            sound(result.selection),
            sound(result.edit),
            result.changed,
            result.quit,
            result.press_start,
            result.confirmed};
}

void session_config_reset(bof3::i32 new_game, ConfigValues values, const bof3::u8* ranges, bof3::u32 button_count) {
    auto& config = *psx::ActiveConsole()->controls->menu.config;
    config = {.new_game = new_game != 0,
              .settings = {values.speed, values.style, values.color, values.mono != 0, values.run != 0},
              .speeds = ranges[0],
              .styles = ranges[1],
              .colors = ranges[2],
              .button_count = button_count};
}

ConfigView session_config_step(ConfigKeys keys) {
    using Menu = bof3::ConfigMenu;
    const auto& controls = psx::ActiveConsole()->controls->menu;
    auto& config = *controls.config;
    const auto before = config;
    const auto effect = controls.advance_config(config, {keys.editing != 0,
                                                         keys.up != 0,
                                                         keys.down != 0,
                                                         keys.left != 0,
                                                         keys.right != 0,
                                                         keys.accept != 0,
                                                         keys.cancel != 0,
                                                         keys.start != 0,
                                                         keys.assignment,
                                                         {keys.bindings, keys.count}});
    constexpr std::array cues{-1, 0, 1, 2, 3, 4, 6};
    return {static_cast<bof3::u8>(1 + static_cast<bof3::u32>(config.phase)),
            static_cast<bof3::u8>(config.row),
            static_cast<bof3::u8>(config.timer),
            effect.reset,
            config.phase == Menu::Phase::Close,
            before.phase == Menu::Phase::Options && config.phase == Menu::Phase::Bindings,
            before.settings.mono != config.settings.mono && !effect.reset,
            cues[static_cast<usize>(effect.first)],
            cues[static_cast<usize>(effect.second)],
            cues[static_cast<usize>(effect.third)],
            effect.binding,
            static_cast<bof3::u32>(effect.swap),
            {static_cast<bof3::u8>(config.settings.speed), static_cast<bof3::u8>(config.settings.style),
             static_cast<bof3::u8>(config.settings.color), config.settings.mono, config.settings.auto_run}};
}

EntryStep session_entry_step(EntryEvent event) {
    return bof3::transition::dispatch_entry(psx::ActiveConsole()->controls->story, event);
}
