#pragma once

/* Pure flat C-compatible POD types shared between host and test game modules.
 * Zero engine internal types, zero STL containers, zero C++ ABI coupling across the DLL seam.
 */

#include <engine/core/scalars.hpp>

namespace test_contract {

using core::i32;
using core::i64;
using core::u32;
using core::u64;

inline constexpr u32 kStateMagic = 0x4F424633u;
inline constexpr u32 kUnitCount = 64u;

inline constexpr u64 kEventPingId = 0x1001ULL;
inline constexpr u64 kEventPongId = 0x1002ULL;
inline constexpr u64 kEventQueryStatsId = 0x1003ULL;
inline constexpr u64 kEventStatsReportId = 0x1004ULL;
inline constexpr u64 kEventFailNextSerializeId = 0x1005ULL;

inline constexpr const char* kFailingRestoreEntrySymbol = "engine_game_module_get_failing_restore_api";

struct PingPod {
    i32 amount = 0;
};

struct PongPod {
    u32 module_rev = 0;
    i64 score = 0;
    u32 ticks = 0;
    i32 multiplier = 1;
};

struct QueryStatsPod {
    u32 reserved = 0;
};

struct StatsReportPod {
    u32 entity_count = 0;
    i64 first_hp = 0;
    i64 first_sp = 0;
    i64 first_combo = 0;
    i64 last_hp = 0;
    i64 last_sp = 0;
    i64 last_combo = 0;
};

struct UnitRecordRev1 {
    i64 hp = 0;
    i64 sp = 0;
};

struct SnapshotRev1 {
    u32 magic = kStateMagic;
    u32 entity_count = 0;
    i64 score = 0;
    u32 ticks = 0;
    UnitRecordRev1 units[kUnitCount]{};
};

struct UnitRecordRev2 {
    i64 sp = 0;
    i64 combo = 0;
    i64 hp = 0;
};

struct SnapshotRev2 {
    u32 magic = kStateMagic;
    u32 entity_count = 0;
    i64 score = 0;
    u32 ticks = 0;
    i32 multiplier = 2;
    UnitRecordRev2 units[kUnitCount]{};
};

} // namespace test_contract
