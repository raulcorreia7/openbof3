#pragma once

#include "../trigger_rules.hpp"

namespace bof3::triggers {

inline constexpr u64 kAllMyriaFriends = FlagBit(12) | FlagBit(13) | FlagBit(14) | FlagBit(15) | FlagBit(16);

// SCENA15  Myria Station & Final Boss
inline constexpr FieldTrigger kScena15Triggers[]{
    {.chapter = 15,
     .area = 173,
     .y = AxisRange::GreaterThan(71.0f),
     .forbidden_flags = FlagBit(1),
     .required_room = 1,
     .effect = StartScene(3, 15)},
    {.chapter = 15,
     .area = 173,
     .x = AxisRange::AtLeast(45.0f),
     .y = AxisRange::HalfOpen(120.0f, 128.0f),
     .required_room = 2,
     .extra = TriggerExtraRule::RequireNoStationEvent81,
     .effect = StartScene(3)},
    {.chapter = 15,
     .area = 174,
     .x = AxisRange::Exact(65.5f),
     .y = AxisRange::HalfOpen(34.0f, 37.0f),
     .required_room = 0,
     .effect = BlockingScene(4)},
    {.chapter = 15,
     .area = 174,
     .x = AxisRange::AtLeast(68.0f),
     .y = AxisRange::HalfOpen(3.0f, 5.0f),
     .forbidden_flags = FlagBit(2),
     .phase = TriggerPhase::Arrive,
     .effect = StartScene(3, 0x14)},
    {.chapter = 15,
     .area = 174,
     .x = AxisRange::AtMost(83.0f),
     .y = AxisRange::HalfOpen(46.0f, 49.0f),
     .required_flags = FlagBit(2),
     .forbidden_flags = FlagBit(4),
     .phase = TriggerPhase::Arrive,
     .effect = StartScene(3, 0x1e)},
    {.chapter = 15,
     .area = 174,
     .x = AxisRange::HalfOpen(35.0f, 39.0f),
     .y = AxisRange::AtMost(58.0f),
     .required_flags = FlagBit(2) | FlagBit(4),
     .forbidden_flags = FlagBit(5),
     .phase = TriggerPhase::Arrive,
     .effect = StartScene(3, 0x28)},
    {.chapter = 15,
     .area = 174,
     .x = AxisRange::Exact(49.0f),
     .y = AxisRange::HalfOpen(39.0f, 41.0f),
     .required_flags = FlagBit(2) | FlagBit(4) | FlagBit(5) | kAllMyriaFriends,
     .phase = TriggerPhase::Arrive,
     .effect = StartScene(5, 5)},
    {.chapter = 15,
     .area = 174,
     .x = AxisRange::Exact(49.0f),
     .y = AxisRange::HalfOpen(39.0f, 41.0f),
     .required_flags = FlagBit(2) | FlagBit(4) | FlagBit(5),
     .phase = TriggerPhase::Arrive,
     .effect = StartScene(5, 0)},
};

} // namespace bof3::triggers
