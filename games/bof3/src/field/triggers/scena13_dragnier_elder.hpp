#pragma once

#include "../trigger_rules.hpp"

namespace bof3::triggers {

constexpr FieldTrigger dragnier_door(FieldTrigger rule, u32 party) noexcept {
    rule.chapter = 13;
    rule.area = 144;
    rule.x = AxisRange::half_open(37.0f, 38.0f);
    rule.y = AxisRange::half_open(29.0f, 31.0f);
    rule.required_room = 2;
    rule.facing_mask = kFacingSea;
    rule.effect = {.setup_party = party, .script_var0 = 1, .blocks_step = true, .script_active = true};
    return rule;
}

// SCENA13  Kombinat / Dragnier / Elder
inline constexpr FieldTrigger kScena13Triggers[]{
    {.chapter = 13,
     .area = 86,
     .x = AxisRange::exact(66.5f),
     .y = AxisRange::half_open(58.0f, 60.0f),
     .forbidden_flags = flag_bit(14),
     .required_room = 1,
     .effect = blocking_scene(4, 20)},
    {.chapter = 13,
     .area = 112,
     .x = AxisRange::half_open(54.0f, 57.0f),
     .y = AxisRange::half_open(50.0f, 54.0f),
     .forbidden_flags = flag_bit(15),
     .required_room = 4,
     .facing_mask = kFacingNotSea,
     .effect = blocking_scene(4)},
    {.chapter = 13,
     .area = 127,
     .x = AxisRange::exact(3.5f),
     .y = AxisRange::half_open(6.0f, 9.0f),
     .required_room = 0,
     .effect = {.set_flag = 6}},
    {.chapter = 13,
     .area = 143,
     .x = AxisRange::exact(59.5f),
     .y = AxisRange::half_open(31.0f, 35.0f),
     .forbidden_flags = flag_bit(20),
     .required_room = 0,
     .effect = blocking_scene(6, 20)},
    {.chapter = 13,
     .area = 143,
     .x = AxisRange::exact(59.5f),
     .y = AxisRange::half_open(31.0f, 35.0f),
     .required_flags = flag_bit(29),
     .forbidden_flags = flag_bit(30),
     .required_room = 0,
     .effect = blocking_scene(8, 5)},
    {.chapter = 13,
     .area = 143,
     .x = AxisRange::exact(66.5f),
     .y = AxisRange::half_open(100.0f, 103.0f),
     .forbidden_flags = flag_bit(17),
     .required_room = 1,
     .effect = blocking_scene(6)},
    // The party setup depends on story flags and the leader at the Dragnier door.
    dragnier_door({.forbidden_flags = flag_bit(0x1b) | flag_bit(0x18), .required_leader = 2}, 1),
    dragnier_door({.forbidden_flags = flag_bit(0x1b) | flag_bit(0x18), .forbidden_leader = 2}, kNoSetupParty),
    dragnier_door(
        {.required_flags = flag_bit(0x18), .forbidden_flags = flag_bit(0x1b) | flag_bit(0x19), .required_leader = 8},
        4),
    dragnier_door(
        {.required_flags = flag_bit(0x18), .forbidden_flags = flag_bit(0x1b) | flag_bit(0x19), .required_leader = 5},
        3),
    dragnier_door({.required_flags = flag_bit(0x18), .forbidden_flags = flag_bit(0x1b) | flag_bit(0x19)}, 2),
    dragnier_door({.required_flags = flag_bit(0x18) | flag_bit(0x19),
                   .forbidden_flags = flag_bit(0x1b) | flag_bit(0x1a),
                   .forbidden_leader = 7},
                  5),
    dragnier_door({.required_flags = flag_bit(0x18) | flag_bit(0x19),
                   .forbidden_flags = flag_bit(0x1b) | flag_bit(0x1a),
                   .required_leader = 7},
                  kNoSetupParty),
    dragnier_door({.required_flags = flag_bit(0x18) | flag_bit(0x19) | flag_bit(0x1a),
                   .forbidden_flags = flag_bit(0x1b),
                   .required_leader = 7},
                  8),
    dragnier_door({.required_flags = flag_bit(0x18) | flag_bit(0x19) | flag_bit(0x1a),
                   .forbidden_flags = flag_bit(0x1b),
                   .forbidden_leader = 7},
                  kNoSetupParty),
    {.chapter = 13,
     .area = 145,
     .x = AxisRange::half_open(10.0f, 12.0f),
     .y = AxisRange::half_open(98.0f, 101.0f),
     .forbidden_flags = flag_bit(11),
     .facing_mask = kFacingSea,
     .extra = TriggerExtraRule::RequireColonyEvent45,
     .effect = {.scene = 3, .sub_step = 20, .setup_party = 9, .blocks_step = true}},
    {.chapter = 13,
     .area = 151,
     .x = AxisRange::exact(20.5f),
     .y = AxisRange::half_open(18.0f, 27.0f),
     .effect = blocking_scene(8, 4)},
    {.chapter = 13,
     .area = 155,
     .x = AxisRange::exact(2.5f),
     .y = AxisRange::half_open(48.0f, 50.0f),
     .forbidden_flags = flag_bit(2),
     .required_room = 0,
     .effect = blocking_scene(2)},
    {.chapter = 13,
     .area = 143,
     .x = AxisRange::half_open(46.0f, 47.0f),
     .y = AxisRange::half_open(31.0f, 35.0f),
     .required_flags = flag_bit(0x1c),
     .forbidden_flags = flag_bit(0x1d),
     .required_room = 0,
     .phase = TriggerPhase::Arrive,
     .effect = blocking_scene(8)},
    {.chapter = 13,
     .area = 145,
     .x = AxisRange::half_open(64.0f, 66.0f),
     .y = AxisRange::half_open(106.0f, 107.0f),
     .forbidden_flags = flag_bit(0x0a),
     .required_room = 5,
     .phase = TriggerPhase::Arrive,
     .effect = {.set_flag = 0x0a}},
};

} // namespace bof3::triggers
