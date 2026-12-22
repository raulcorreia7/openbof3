#pragma once

#include "../trigger_rules.hpp"

namespace bof3::triggers {

// SCENA11  Mariner Voyage
inline constexpr FieldTrigger kScena11Triggers[]{
    {.chapter = 11,
     .area = 121,
     .x = AxisRange::AtMost(22.0f),
     .forbidden_flags = FlagBit(0),
     .phase = TriggerPhase::Arrive,
     .facing_mask = kFacingSea,
     .effect = BlockingScene(1, 0)},
    {.chapter = 11,
     .area = 121,
     .x = AxisRange::AtMost(22.0f),
     .forbidden_flags = FlagBit(0),
     .phase = TriggerPhase::Arrive,
     .facing_mask = kFacingNotSea,
     .effect = BlockingScene(1, 0x32)},
    {.chapter = 11,
     .area = 121,
     .x = AxisRange::AtMost(22.0f),
     .required_flags = FlagBit(0),
     .phase = TriggerPhase::Arrive,
     .effect = BlockingScene(1, 0x3c)},
};

} // namespace bof3::triggers
