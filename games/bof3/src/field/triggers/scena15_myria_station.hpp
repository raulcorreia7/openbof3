#pragma once

#include "../trigger_rules.hpp"

namespace bof3::triggers {

inline constexpr u64 kAllMyriaFriends = flag_bit(12) | flag_bit(13) | flag_bit(14) | flag_bit(15) | flag_bit(16);

// SCENA15  Myria Station & Final Boss
inline constexpr FieldTrigger kScena15Triggers[]{
    {.chapter = 15,
     .area = 173,
     .y = AxisRange::greater_than(71.0f),
     .forbidden_flags = flag_bit(1),
     .required_room = 1,
     .effect = start_scene(3, 15)},
    {.chapter = 15,
     .area = 173,
     .x = AxisRange::at_least(45.0f),
     .y = AxisRange::half_open(120.0f, 128.0f),
     .required_room = 2,
     .extra = TriggerExtraRule::RequireNoStationEvent81,
     .effect = start_scene(3)},
    {.chapter = 15,
     .area = 174,
     .x = AxisRange::exact(65.5f),
     .y = AxisRange::half_open(34.0f, 37.0f),
     .required_room = 0,
     .effect = blocking_scene(4)},
    {.chapter = 15,
     .area = 174,
     .x = AxisRange::at_least(68.0f),
     .y = AxisRange::half_open(3.0f, 5.0f),
     .forbidden_flags = flag_bit(2),
     .phase = TriggerPhase::Arrive,
     .effect = start_scene(3, 0x14)},
    {.chapter = 15,
     .area = 174,
     .x = AxisRange::at_most(83.0f),
     .y = AxisRange::half_open(46.0f, 49.0f),
     .required_flags = flag_bit(2),
     .forbidden_flags = flag_bit(4),
     .phase = TriggerPhase::Arrive,
     .effect = start_scene(3, 0x1e)},
    {.chapter = 15,
     .area = 174,
     .x = AxisRange::half_open(35.0f, 39.0f),
     .y = AxisRange::at_most(58.0f),
     .required_flags = flag_bit(2) | flag_bit(4),
     .forbidden_flags = flag_bit(5),
     .phase = TriggerPhase::Arrive,
     .effect = start_scene(3, 0x28)},
    {.chapter = 15,
     .area = 174,
     .x = AxisRange::exact(49.0f),
     .y = AxisRange::half_open(39.0f, 41.0f),
     .required_flags = flag_bit(2) | flag_bit(4) | flag_bit(5) | kAllMyriaFriends,
     .phase = TriggerPhase::Arrive,
     .effect = start_scene(5, 5)},
    {.chapter = 15,
     .area = 174,
     .x = AxisRange::exact(49.0f),
     .y = AxisRange::half_open(39.0f, 41.0f),
     .required_flags = flag_bit(2) | flag_bit(4) | flag_bit(5),
     .phase = TriggerPhase::Arrive,
     .effect = start_scene(5, 0)},
};

} // namespace bof3::triggers
