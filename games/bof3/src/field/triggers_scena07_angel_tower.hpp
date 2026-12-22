#pragma once

#include "trigger_rules.hpp"

namespace bof3::triggers {

// SCENA07  Angel Tower
inline constexpr FieldTrigger kScena07AngelTowerTriggers[]{
    {.chapter = 7,
     .area = 74,
     .x = AxisRange::exact(52.5f),
     .y = AxisRange::half_open(19.0f, 23.0f),
     .required_flags = flag_bit(4),
     .forbidden_flags = flag_bit(7),
     .effect = blocking_scene(5)},
    {.chapter = 7,
     .area = 82,
     .x = AxisRange::half_open(34.0f, 38.0f),
     .y = AxisRange::half_open(60.0f, 65.0f),
     .forbidden_flags = flag_bit(4),
     .facing_mask = kFacingNotDown,
     .effect = {.blocks_step = true, .script_active = true}},
    {.chapter = 7,
     .area = 82,
     .x = AxisRange::half_open(34.0f, 38.0f),
     .y = AxisRange::half_open(60.0f, 65.0f),
     .required_flags = flag_bit(4),
     .facing_mask = kFacingNotDown,
     .extra = TriggerExtraRule::RequireNoGarr,
     .effect = {.blocks_step = true, .script_active = true}},
    {.chapter = 7,
     .area = 85,
     .x = AxisRange::half_open(37.0f, 39.0f),
     .y = AxisRange::exact(28.5f),
     .forbidden_flags = flag_bit(9),
     .effect = {.scene = 6, .sub_step = 5, .message_id = 2, .blocks_step = true, .script_active = true}},
    {.chapter = 7,
     .area = 105,
     .y = AxisRange::at_least(30.0f),
     .facing_mask = kFacingGe3,
     .effect = {.scene = 8, .message_id = 1, .blocks_step = true, .script_active = true}},
    {.chapter = 7,
     .area = 175,
     .x = AxisRange::half_open(24.0f, 46.0f),
     .y = AxisRange::half_open(32.0f, 37.0f),
     .required_flags = flag_bit(0),
     .forbidden_flags = flag_bit(1),
     .effect = blocking_scene(2)},
    {.chapter = 7,
     .area = 103,
     .x = AxisRange::half_open(74.0f, 76.0f),
     .y = AxisRange::at_most(32.0f),
     .forbidden_flags = flag_bit(3),
     .phase = TriggerPhase::Arrive,
     .effect = blocking_scene(4)},
};

} // namespace bof3::triggers
