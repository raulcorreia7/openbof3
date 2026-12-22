#pragma once

#include "trigger_rules.hpp"

namespace bof3::triggers {

// SCENA04  Momo's Tower
inline constexpr FieldTrigger kScena04TowerTriggers[]{
    {.chapter = 4,
     .area = 40,
     .x = AxisRange::half_open(87.0f, 91.0f),
     .y = AxisRange::half_open(19.0f, 22.0f),
     .forbidden_flags = flag_bit(2),
     .facing_mask = kFacingNotDown,
     .effect = {.scene = 1, .sub_step = 1, .set_flag = 2, .blocks_step = true, .script_active = true}},
    {.chapter = 4,
     .area = 40,
     .x = AxisRange::half_open(87.0f, 91.0f),
     .y = AxisRange::half_open(11.0f, 17.0f),
     .required_flags = flag_bit(2),
     .forbidden_flags = flag_bit(3),
     .facing_mask = kFacingNotDown,
     .effect = {.scene = 1, .message_id = 2, .blocks_step = true, .script_active = true}},
    {.chapter = 4,
     .area = 40,
     .x = AxisRange::exact(77.5f),
     .y = AxisRange::half_open(24.0f, 26.0f),
     .required_flags = flag_bit(2),
     .forbidden_flags = flag_bit(3),
     .effect = {.scene = 1, .message_id = 3, .blocks_step = true, .script_active = true}},
    {.chapter = 4,
     .area = 40,
     .x = AxisRange::half_open(31.0f, 34.0f),
     .y = AxisRange::exact(36.5f),
     .required_flags = flag_bit(2) | flag_bit(3),
     .forbidden_flags = flag_bit(7),
     .effect = {.scene = 1, .message_id = 38, .blocks_step = true, .script_active = true}},
    {.chapter = 4,
     .area = 48,
     .x = AxisRange::cell_range(0x83u, 0x84u),
     .y = AxisRange::cell(6),
     .phase = TriggerPhase::CellInteract,
     .facing_mask = facing_bit(5),
     .effect = blocking_scene(2)},
};

} // namespace bof3::triggers
