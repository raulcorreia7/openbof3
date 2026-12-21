#pragma once

#include <bof3/cage_escape.hpp>
#include <bof3/campaign_entry.hpp>
#include <bof3/cedar_scene.hpp>
#include <bof3/chapter_flow.hpp>
#include <bof3/mine_triggers.hpp>
#include <bof3/play_clock.hpp>
#include <bof3/scenario_conditions.hpp>
#include <bof3/scenario_state.hpp>
#include <bof3/scenario_variables.hpp>
#include <bof3/whelp_scene.hpp>
#include <bof3/woods_triggers.hpp>

#include <cstdint>
#include <span>
#include <tuple>

namespace bof3 {

struct StoryBindings {
    ScenarioState* scene{};
    const PlayClock* clock{};
    const ScenarioConditions* conditions{};
    const ScenarioVariables* variables{};
    CageEscape* cage{};
    CageEscape::Cue (*advance_cage)(CageEscape&, const CageEscape::Input&) noexcept =
        [](CageEscape& scene, const CageEscape::Input& input) noexcept { return scene.advance(input); };
    const ChapterFlow* chapters{};
    CampaignEntry* entry{};
    void (*advance_entry)(CampaignEntry&, CampaignEntry::Event) noexcept =
        [](CampaignEntry& entry, CampaignEntry::Event event) noexcept { entry.advance(event); };
    const WoodsTriggers* woods{};
    WoodsEvent (*woods_hit)(const WoodsTriggers&, WoodsTriggers::Input) noexcept =
        [](const WoodsTriggers& triggers, WoodsTriggers::Input input) noexcept {
            return WoodsTriggers::test(triggers.rules, input);
        };
    const MineTriggers* mine{};
    MineTriggers::Effect (*mine_step)(const MineTriggers&, unsigned, unsigned, int,
                                      std::span<const std::uint8_t>) noexcept =
        [](const MineTriggers& triggers, unsigned area, unsigned room, int column,
           std::span<const std::uint8_t> flags) noexcept { return triggers.test(area, room, column, flags); };
    CedarScene* cedar{};
    CedarScene::Cue (*advance_cedar)(CedarScene&, CedarScene::Input) noexcept =
        [](CedarScene& scene, CedarScene::Input input) noexcept { return scene.advance(input); };
    WhelpScene* whelp{};
    WhelpScene::Effects (*advance_whelp)(WhelpScene&, const WhelpScene::Input&, bool) noexcept =
        [](WhelpScene& scene, const WhelpScene::Input& input, bool rolled) noexcept {
            return scene.advance(input, rolled);
        };

    [[nodiscard]] auto resources(this auto& self) noexcept {
        return std::tie(self.scene, self.clock, self.conditions, self.variables, self.chapters, self.entry, self.mine,
                        self.woods, self.cedar, self.whelp, self.cage);
    }

    [[nodiscard]] bool valid() const noexcept {
        return scene && clock && clock->valid() && conditions && conditions->valid() && variables &&
               variables->valid() && cage && advance_cage && chapters && chapters->select && entry && advance_entry &&
               woods && woods_hit && mine && mine_step && cedar && advance_cedar && whelp && advance_whelp;
    }
};

} // namespace bof3
