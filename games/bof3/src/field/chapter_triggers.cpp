#include <bof3/field_triggers.hpp>
#include <bof3/mine_triggers.hpp>
#include <bof3/woods_triggers.hpp>

#include "childhood_triggers.hpp"
#include "triggers/scena08_adult_timeskip.hpp"
#include "triggers/scena09_hidden_factory.hpp"
#include "triggers/scena10_sea_and_guild.hpp"
#include "triggers/scena11_mariner_voyage.hpp"
#include "triggers/scena12_black_ship.hpp"
#include "triggers/scena13_dragnier_elder.hpp"
#include "triggers/scena14_desert_caer_xhan.hpp"
#include "triggers/scena15_myria_station.hpp"

#include <array>
#include <iterator>

namespace bof3 {
namespace {

consteval auto BuildChapterTriggers() {
    using namespace triggers;

    // Direct queries use declaration order. Spawned entities use the same
    // priority even when the registry iterates in a different order.
    constexpr auto kCount = MineTriggers::kDefaults.size() + WoodsTriggers::kDefaults.size() +
                            std::size(kChildhoodTriggers) + std::size(kScena08Triggers) + std::size(kScena09Triggers) +
                            std::size(kScena10Triggers) + std::size(kScena11Triggers) + std::size(kScena12Triggers) +
                            std::size(kScena13Triggers) + std::size(kScena14Triggers) + std::size(kScena15Triggers);
    std::array<FieldTrigger, kCount> list{};
    u32 order = 0;
    const auto add = [&](FieldTrigger trigger) {
        trigger.priority = order;
        list[order++] = trigger;
    };
    const auto add_all = [&](std::span<const FieldTrigger> triggers) {
        for (const auto& trigger : triggers) add(trigger);
    };

    // SCENA00 uses the same columns and conditions as the campaign's step handler.
    for (const auto& rule : MineTriggers::kDefaults) {
        add({.chapter = 0,
             .area = rule.area,
             .x = AxisRange::Cell(rule.column),
             .required_flags = rule.required ? FlagBit(rule.flag) : 0u,
             .forbidden_flags = rule.required ? 0u : FlagBit(rule.flag),
             .required_room = rule.room,
             .phase = TriggerPhase::Step,
             .effect = {.scene = rule.effect.scene,
                        .blocks_step = rule.effect.blocks_step,
                        .script_active = rule.effect.script_active}});
    }

    // SCENA01 uses the campaign's step and cell rules.
    for (const auto& rule : WoodsTriggers::kDefaults) {
        const auto& hit = rule.effect;
        add({.chapter = 1,
             .area = rule.area,
             .x = rule.x,
             .y = rule.y,
             .required_flags = rule.required,
             .forbidden_flags = rule.forbidden,
             .phase = rule.facing < 0 ? TriggerPhase::Step : TriggerPhase::CellInteract,
             .facing_mask = rule.facing < 0 ? kFacingAny : FacingBit(static_cast<u32>(rule.facing)),
             .effect = {.scene = hit.scene,
                        .sub_step = hit.sub_step,
                        .warp_area = hit.warp_area,
                        .warp_pos = {hit.warp_x, hit.warp_y},
                        .warp_facing = hit.warp_facing,
                        .set_flag = hit.set_flag,
                        .script_var0 = hit.request < 0 ? 0u : static_cast<u32>(hit.request),
                        .blocks_step = hit.blocks_step,
                        .script_active = hit.script_active,
                        .preserve_sub_step = hit.preserve_sub_step,
                        .write_script_var0 = hit.request >= 0,
                        .script_var2 = hit.signal,
                        .door_sound = hit.door_sound,
                        .switch_entry = hit.switch_entry}});
    }

    add_all(kChildhoodTriggers);
    add_all(kScena08Triggers);
    add_all(kScena09Triggers);
    add_all(kScena10Triggers);
    add_all(kScena11Triggers);
    add_all(kScena12Triggers);
    add_all(kScena13Triggers);
    add_all(kScena14Triggers);
    add_all(kScena15Triggers);
    // SCENA16..19 have no step or arrival triggers.
    return list;
}

} // namespace

std::span<const FieldTrigger> AllChapterTriggers() noexcept {
    static constexpr auto kTable = BuildChapterTriggers();
    return kTable;
}

} // namespace bof3
