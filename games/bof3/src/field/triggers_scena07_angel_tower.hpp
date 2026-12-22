#pragma once

#include "trigger_rules.hpp"

namespace bof3::triggers {

// SCENA07  Angel Tower
inline constexpr FieldTrigger kScena07AngelTowerTriggers[]{
    {.chapter = 7,
     .area = 74,
     .x = AxisRange::Exact(52.5f),
     .y = AxisRange::HalfOpen(19.0f, 23.0f),
     .required_flags = FlagBit(4),
     .forbidden_flags = FlagBit(7),
     .effect = BlockingScene(5)},
    {.chapter = 7,
     .area = 82,
     .x = AxisRange::HalfOpen(34.0f, 38.0f),
     .y = AxisRange::HalfOpen(60.0f, 65.0f),
     .forbidden_flags = FlagBit(4),
     .facing_mask = kFacingNotDown,
     .effect = {.blocks_step = true, .script_active = true}},
    {.chapter = 7,
     .area = 82,
     .x = AxisRange::HalfOpen(34.0f, 38.0f),
     .y = AxisRange::HalfOpen(60.0f, 65.0f),
     .required_flags = FlagBit(4),
     .facing_mask = kFacingNotDown,
     .extra = TriggerExtraRule::RequireNoGarr,
     .effect = {.blocks_step = true, .script_active = true}},
    {.chapter = 7,
     .area = 85,
     .x = AxisRange::HalfOpen(37.0f, 39.0f),
     .y = AxisRange::Exact(28.5f),
     .forbidden_flags = FlagBit(9),
     .effect = {.scene = 6, .sub_step = 5, .message_id = 2, .blocks_step = true, .script_active = true}},
    {.chapter = 7,
     .area = 105,
     .y = AxisRange::AtLeast(30.0f),
     .facing_mask = kFacingGe3,
     .effect = {.scene = 8, .message_id = 1, .blocks_step = true, .script_active = true}},
    {.chapter = 7,
     .area = 175,
     .x = AxisRange::HalfOpen(24.0f, 46.0f),
     .y = AxisRange::HalfOpen(32.0f, 37.0f),
     .required_flags = FlagBit(0),
     .forbidden_flags = FlagBit(1),
     .effect = BlockingScene(2)},
    {.chapter = 7,
     .area = 103,
     .x = AxisRange::HalfOpen(74.0f, 76.0f),
     .y = AxisRange::AtMost(32.0f),
     .forbidden_flags = FlagBit(3),
     .phase = TriggerPhase::Arrive,
     .effect = BlockingScene(4)},
};

} // namespace bof3::triggers
