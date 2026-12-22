#pragma once

#include <bof3/cage_escape.hpp>
#include <bof3/campaign_entry.hpp>
#include <bof3/chapter_flow.hpp>
#include <bof3/domain/scene/cedar_scene.hpp>
#include <bof3/domain/scene/whelp_scene.hpp>
#include <bof3/mine_triggers.hpp>
#include <bof3/play_clock.hpp>
#include <bof3/scenario_conditions.hpp>
#include <bof3/scenario_state.hpp>
#include <bof3/scenario_variables.hpp>
#include <bof3/types.hpp>
#include <bof3/woods_triggers.hpp>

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
        [](CageEscape& scene, const CageEscape::Input& input) noexcept { return scene.Advance(input); };
    const ChapterFlow* chapters{};
    CampaignEntry* entry{};
    void (*advance_entry)(CampaignEntry&, CampaignEntry::Event) noexcept =
        [](CampaignEntry& entry, CampaignEntry::Event event) noexcept { entry.Advance(event); };
    const WoodsTriggers* woods{};
    WoodsEvent (*woods_hit)(const WoodsTriggers&, WoodsTriggers::Input) noexcept =
        [](const WoodsTriggers& triggers, WoodsTriggers::Input input) noexcept {
            return WoodsTriggers::Test(triggers.rules, input);
        };
    const MineTriggers* mine{};
    MineTriggers::Effect (*mine_step)(const MineTriggers&, u32, u32, i32, std::span<const u8>) noexcept =
        [](const MineTriggers& triggers, u32 area, u32 room, i32 column, std::span<const u8> flags) noexcept {
            return triggers.Test(area, room, column, flags);
        };
    CedarScene* cedar{};
    CedarScene::Cue (*advance_cedar)(CedarScene&, CedarScene::Input) noexcept =
        [](CedarScene& scene, CedarScene::Input input) noexcept { return scene.Advance(input); };
    WhelpScene* whelp{};
    WhelpScene::Effects (*advance_whelp)(WhelpScene&, const WhelpScene::Input&, bool) noexcept =
        [](WhelpScene& scene, const WhelpScene::Input& input, bool rolled) noexcept {
            return scene.Advance(input, rolled);
        };

    [[nodiscard]] auto Resources(this auto& self) noexcept {
        return std::tie(self.scene, self.clock, self.conditions, self.variables, self.chapters, self.entry, self.mine,
                        self.woods, self.cedar, self.whelp, self.cage);
    }

    [[nodiscard]] bool Valid() const noexcept {
        return scene && clock && clock->Valid() && conditions && conditions->Valid() && variables &&
               variables->Valid() && cage && advance_cage && chapters && chapters->select && entry && advance_entry &&
               woods && woods_hit && mine && mine_step && cedar && advance_cedar && whelp && advance_whelp;
    }
};

} // namespace bof3
