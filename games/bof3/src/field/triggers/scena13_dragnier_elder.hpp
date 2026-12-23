#pragma once

#include "../trigger_rules.hpp"

namespace bof3::triggers {

inline constexpr u32 kScena13Chapter = 13;
inline constexpr u32 kDragnierDoorArea = 144;
inline constexpr f32 kDragnierDoorMinX = 37.0f;
inline constexpr f32 kDragnierDoorMaxX = 38.0f;
inline constexpr f32 kDragnierDoorMinY = 29.0f;
inline constexpr f32 kDragnierDoorMaxY = 31.0f;

constexpr FieldTrigger DragnierDoor(FieldTrigger rule, u32 party) noexcept {
    rule.chapter = kScena13Chapter;
    rule.area = kDragnierDoorArea;
    rule.x = AxisRange::HalfOpen(kDragnierDoorMinX, kDragnierDoorMaxX);
    rule.y = AxisRange::HalfOpen(kDragnierDoorMinY, kDragnierDoorMaxY);
    rule.required_room = 2;
    rule.facing_mask = kFacingSea;
    rule.effect = {.setup_party = party, .script_var0 = 1, .blocks_step = true, .script_active = true};
    return rule;
}

// SCENA13  Kombinat / Dragnier / Elder
inline constexpr FieldTrigger kScena13Triggers[]{
    {.chapter = 13,
     .area = 86,
     .x = AxisRange::Exact(66.5f),
     .y = AxisRange::HalfOpen(58.0f, 60.0f),
     .forbidden_flags = FlagBit(14),
     .required_room = 1,
     .effect = BlockingScene(4, 20)},
    {.chapter = 13,
     .area = 112,
     .x = AxisRange::HalfOpen(54.0f, 57.0f),
     .y = AxisRange::HalfOpen(50.0f, 54.0f),
     .forbidden_flags = FlagBit(15),
     .required_room = 4,
     .facing_mask = kFacingNotSea,
     .effect = BlockingScene(4)},
    {.chapter = 13,
     .area = 127,
     .x = AxisRange::Exact(3.5f),
     .y = AxisRange::HalfOpen(6.0f, 9.0f),
     .required_room = 0,
     .effect = {.set_flag = 6}},
    {.chapter = 13,
     .area = 143,
     .x = AxisRange::Exact(59.5f),
     .y = AxisRange::HalfOpen(31.0f, 35.0f),
     .forbidden_flags = FlagBit(20),
     .required_room = 0,
     .effect = BlockingScene(6, 20)},
    {.chapter = 13,
     .area = 143,
     .x = AxisRange::Exact(59.5f),
     .y = AxisRange::HalfOpen(31.0f, 35.0f),
     .required_flags = FlagBit(29),
     .forbidden_flags = FlagBit(30),
     .required_room = 0,
     .effect = BlockingScene(8, 5)},
    {.chapter = 13,
     .area = 143,
     .x = AxisRange::Exact(66.5f),
     .y = AxisRange::HalfOpen(100.0f, 103.0f),
     .forbidden_flags = FlagBit(17),
     .required_room = 1,
     .effect = BlockingScene(6)},
    // The party setup depends on story flags and the leader at the Dragnier door.
    DragnierDoor({.forbidden_flags = FlagBit(0x1b) | FlagBit(0x18), .required_leader = 2}, 1),
    DragnierDoor({.forbidden_flags = FlagBit(0x1b) | FlagBit(0x18), .forbidden_leader = 2}, kNoSetupParty),
    DragnierDoor(
        {.required_flags = FlagBit(0x18), .forbidden_flags = FlagBit(0x1b) | FlagBit(0x19), .required_leader = 8}, 4),
    DragnierDoor(
        {.required_flags = FlagBit(0x18), .forbidden_flags = FlagBit(0x1b) | FlagBit(0x19), .required_leader = 5}, 3),
    DragnierDoor({.required_flags = FlagBit(0x18), .forbidden_flags = FlagBit(0x1b) | FlagBit(0x19)}, 2),
    DragnierDoor({.required_flags = FlagBit(0x18) | FlagBit(0x19),
                  .forbidden_flags = FlagBit(0x1b) | FlagBit(0x1a),
                  .forbidden_leader = 7},
                 5),
    DragnierDoor({.required_flags = FlagBit(0x18) | FlagBit(0x19),
                  .forbidden_flags = FlagBit(0x1b) | FlagBit(0x1a),
                  .required_leader = 7},
                 kNoSetupParty),
    DragnierDoor({.required_flags = FlagBit(0x18) | FlagBit(0x19) | FlagBit(0x1a),
                  .forbidden_flags = FlagBit(0x1b),
                  .required_leader = 7},
                 8),
    DragnierDoor({.required_flags = FlagBit(0x18) | FlagBit(0x19) | FlagBit(0x1a),
                  .forbidden_flags = FlagBit(0x1b),
                  .forbidden_leader = 7},
                 kNoSetupParty),
    {.chapter = 13,
     .area = 145,
     .x = AxisRange::HalfOpen(10.0f, 12.0f),
     .y = AxisRange::HalfOpen(98.0f, 101.0f),
     .forbidden_flags = FlagBit(11),
     .facing_mask = kFacingSea,
     .extra = TriggerExtraRule::RequireColonyEvent45,
     .effect = {.scene = 3, .sub_step = 20, .setup_party = 9, .blocks_step = true}},
    {.chapter = 13,
     .area = 151,
     .x = AxisRange::Exact(20.5f),
     .y = AxisRange::HalfOpen(18.0f, 27.0f),
     .effect = BlockingScene(8, 4)},
    {.chapter = 13,
     .area = 155,
     .x = AxisRange::Exact(2.5f),
     .y = AxisRange::HalfOpen(48.0f, 50.0f),
     .forbidden_flags = FlagBit(2),
     .required_room = 0,
     .effect = BlockingScene(2)},
    {.chapter = 13,
     .area = 143,
     .x = AxisRange::HalfOpen(46.0f, 47.0f),
     .y = AxisRange::HalfOpen(31.0f, 35.0f),
     .required_flags = FlagBit(0x1c),
     .forbidden_flags = FlagBit(0x1d),
     .required_room = 0,
     .phase = TriggerPhase::Arrive,
     .effect = BlockingScene(8)},
    {.chapter = 13,
     .area = 145,
     .x = AxisRange::HalfOpen(64.0f, 66.0f),
     .y = AxisRange::HalfOpen(106.0f, 107.0f),
     .forbidden_flags = FlagBit(0x0a),
     .required_room = 5,
     .phase = TriggerPhase::Arrive,
     .effect = {.set_flag = 0x0a}},
};

} // namespace bof3::triggers
