#pragma once

#include "trigger_rules.hpp"

namespace bof3::triggers {

// SCENA04  Momo's Tower
inline constexpr FieldTrigger kScena04TowerTriggers[]{
    {.chapter = 4,
     .area = 40,
     .x = AxisRange::HalfOpen(87.0f, 91.0f),
     .y = AxisRange::HalfOpen(19.0f, 22.0f),
     .forbidden_flags = FlagBit(2),
     .facing_mask = kFacingNotDown,
     .effect = {.scene = 1, .sub_step = 1, .set_flag = 2, .blocks_step = true, .script_active = true}},
    {.chapter = 4,
     .area = 40,
     .x = AxisRange::HalfOpen(87.0f, 91.0f),
     .y = AxisRange::HalfOpen(11.0f, 17.0f),
     .required_flags = FlagBit(2),
     .forbidden_flags = FlagBit(3),
     .facing_mask = kFacingNotDown,
     .effect = {.scene = 1, .message_id = 2, .blocks_step = true, .script_active = true}},
    {.chapter = 4,
     .area = 40,
     .x = AxisRange::Exact(77.5f),
     .y = AxisRange::HalfOpen(24.0f, 26.0f),
     .required_flags = FlagBit(2),
     .forbidden_flags = FlagBit(3),
     .effect = {.scene = 1, .message_id = 3, .blocks_step = true, .script_active = true}},
    {.chapter = 4,
     .area = 40,
     .x = AxisRange::HalfOpen(31.0f, 34.0f),
     .y = AxisRange::Exact(36.5f),
     .required_flags = FlagBit(2) | FlagBit(3),
     .forbidden_flags = FlagBit(7),
     .effect = {.scene = 1, .message_id = 38, .blocks_step = true, .script_active = true}},
    {.chapter = 4,
     .area = 48,
     .x = AxisRange::CellRange(0x83u, 0x84u),
     .y = AxisRange::Cell(6),
     .phase = TriggerPhase::CellInteract,
     .facing_mask = FacingBit(5),
     .effect = BlockingScene(2)},
};

} // namespace bof3::triggers
