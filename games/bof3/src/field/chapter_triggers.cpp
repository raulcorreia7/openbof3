#include <bof3/field_triggers.hpp>
#include <bof3/mine_triggers.hpp>
#include <bof3/woods_triggers.hpp>

#include "adulthood_triggers.hpp"
#include "childhood_triggers.hpp"

#include <array>
#include <iterator>

namespace bof3 {
namespace {

consteval auto build_chapter_triggers() {
    using namespace triggers;

    // Direct queries use declaration order. Spawned entities use the same
    // priority even when the registry iterates in a different order.
    constexpr auto count = MineTriggers::defaults.size() + WoodsTriggers::defaults.size() +
                           std::size(kChildhoodTriggers) + std::size(kAdulthoodTriggers);
    std::array<FieldTrigger, count> list{};
    u32 order = 0;
    const auto add = [&](FieldTrigger trigger) {
        trigger.priority = order;
        list[order++] = trigger;
    };

    // SCENA00 uses the same columns and conditions as the campaign's step handler.
    for (const auto& rule : MineTriggers::defaults) {
        add({.chapter = 0,
             .area = rule.area,
             .phase = TriggerPhase::Step,
             .x = AxisRange::cell(rule.column),
             .required_flags = rule.required ? flag_bit(rule.flag) : 0u,
             .forbidden_flags = rule.required ? 0u : flag_bit(rule.flag),
             .required_room = rule.room,
             .effect = {.scene = rule.effect.scene,
                        .blocks_step = rule.effect.blocks_step,
                        .script_active = rule.effect.script_active}});
    }

    // SCENA01 uses the campaign's step and cell rules.
    for (const auto& rule : WoodsTriggers::defaults) {
        const auto& hit = rule.effect;
        add({.chapter = 1,
             .area = rule.area,
             .phase = rule.facing < 0 ? TriggerPhase::Step : TriggerPhase::CellInteract,
             .x = rule.x,
             .y = rule.y,
             .required_flags = rule.required,
             .forbidden_flags = rule.forbidden,
             .facing_mask = rule.facing < 0 ? kFacingAny : facing_bit(static_cast<u32>(rule.facing)),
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

    for (const auto& trigger : kChildhoodTriggers) add(trigger);
    for (const auto& trigger : kAdulthoodTriggers) add(trigger);
    // SCENA16..19 have no step or arrival triggers.
    return list;
}

} // namespace

std::span<const FieldTrigger> all_chapter_triggers() noexcept {
    static constexpr auto table = build_chapter_triggers();
    return table;
}

} // namespace bof3
