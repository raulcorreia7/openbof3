#pragma once

#include <bof3/config_menu.hpp>
#include <bof3/continue_menu.hpp>
#include <bof3/diary_menu.hpp>
#include <bof3/menu_exit.hpp>
#include <bof3/menu_labels.hpp>
#include <bof3/name_editor.hpp>
#include <bof3/title_choice.hpp>
#include <bof3/title_sequence.hpp>
#include <bof3/types.hpp>

#include <span>
#include <tuple>

namespace bof3 {

struct MenuBindings {
    TitleSequence* title{};
    TitleSequence::Action (*advance_title)(TitleSequence&, const TitleSequence::Input&) noexcept =
        [](TitleSequence& sequence, const TitleSequence::Input& input) noexcept { return sequence.Advance(input); };
    const MenuLabels* labels{};
    TitleChoice* choice{};
    const ContinueMenu* load{};
    const DiaryMenu* diary{};
    TitleChoice::Destination (*leave_menu)(const TitleChoice&, bool, StartingRoster, i32 (*)(),
                                           void (*)(u32)) = LeaveStartMenu;
    NameEditor* editor{};
    ConfigMenu* config{};
    ConfigMenu::Step (*advance_config)(ConfigMenu&, ConfigMenu::Input) noexcept =
        [](ConfigMenu& menu, ConfigMenu::Input input) noexcept { return menu.Advance(input); };
    TitleChoice::Notice (*begin_choice)(TitleChoice&, TitleChoice::Card, TitleChoice::Card) noexcept =
        [](TitleChoice& menu, TitleChoice::Card first, TitleChoice::Card second) noexcept {
            return menu.begin(first, second);
        };
    TitleChoice::Step (*choose)(TitleChoice&, TitleChoice::Input) noexcept =
        [](TitleChoice& menu, TitleChoice::Input input) noexcept { return menu.Advance(input); };
    void (*reset_name)(NameEditor&, std::span<const NameEditor::Glyph>) =
        [](NameEditor& name, std::span<const NameEditor::Glyph> initial) { name.Reset(initial); };
    NameEditor::Effects (*edit_name)(NameEditor&, NameEditor::Grid, std::span<const NameEditor::Glyph>,
                                     NameEditor::Input) noexcept =
        [](NameEditor& name, NameEditor::Grid grid, std::span<const NameEditor::Glyph> fallback,
           NameEditor::Input input) noexcept { return name.Advance(grid, fallback, input); };

    [[nodiscard]] auto Resources(this auto& self) noexcept {
        return std::tie(self.title, self.labels, self.choice, self.load, self.diary, self.editor, self.config);
    }

    [[nodiscard]] bool Valid() const noexcept {
        return title && advance_title && labels && choice && load && load->Valid() && diary && diary->Valid() &&
               begin_choice && choose && leave_menu && editor && reset_name && edit_name && config && advance_config;
    }
};

} // namespace bof3
