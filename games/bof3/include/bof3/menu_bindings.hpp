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
        [](TitleSequence& sequence, const TitleSequence::Input& input) noexcept { return sequence.advance(input); };
    const MenuLabels* labels{};
    TitleChoice* choice{};
    const ContinueMenu* load{};
    const DiaryMenu* diary{};
    TitleChoice::Destination (*leave_menu)(const TitleChoice&, bool, StartingRoster, i32 (*)(),
                                           void (*)(u32)) = leave_start_menu;
    NameEditor* editor{};
    ConfigMenu* config{};
    ConfigMenu::Step (*advance_config)(ConfigMenu&, ConfigMenu::Input) noexcept =
        [](ConfigMenu& menu, ConfigMenu::Input input) noexcept { return menu.advance(input); };
    TitleChoice::Notice (*begin_choice)(TitleChoice&, TitleChoice::Card, TitleChoice::Card) noexcept =
        [](TitleChoice& menu, TitleChoice::Card first, TitleChoice::Card second) noexcept {
            return menu.begin(first, second);
        };
    TitleChoice::Step (*choose)(TitleChoice&, TitleChoice::Input) noexcept =
        [](TitleChoice& menu, TitleChoice::Input input) noexcept { return menu.advance(input); };
    void (*reset_name)(NameEditor&, std::span<const NameEditor::Glyph>) =
        [](NameEditor& name, std::span<const NameEditor::Glyph> initial) { name.reset(initial); };
    NameEditor::Effects (*edit_name)(NameEditor&, NameEditor::Grid, std::span<const NameEditor::Glyph>,
                                     NameEditor::Input) noexcept =
        [](NameEditor& name, NameEditor::Grid grid, std::span<const NameEditor::Glyph> fallback,
           NameEditor::Input input) noexcept { return name.advance(grid, fallback, input); };

    [[nodiscard]] auto resources(this auto& self) noexcept {
        return std::tie(self.title, self.labels, self.choice, self.load, self.diary, self.editor, self.config);
    }

    [[nodiscard]] bool valid() const noexcept {
        return title && advance_title && labels && choice && load && load->valid() && diary && diary->valid() &&
               begin_choice && choose && leave_menu && editor && reset_name && edit_name && config && advance_config;
    }
};

} // namespace bof3
