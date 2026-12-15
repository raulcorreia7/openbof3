#pragma once

/* Pure flat C-compatible POD types shared between host and test game modules.
 * Zero EnTT types, zero STL containers, zero C++ ABI coupling across the DLL seam.
 */

#include <stdint.h>

namespace test_contract {

inline constexpr uint32_t kStateMagic = 0x4F424633u;
inline constexpr uint32_t kUnitCount = 64u;

inline constexpr uint64_t kEventPingId = 0x1001ULL;
inline constexpr uint64_t kEventPongId = 0x1002ULL;
inline constexpr uint64_t kEventQueryStatsId = 0x1003ULL;
inline constexpr uint64_t kEventStatsReportId = 0x1004ULL;

struct PingPod {
    int32_t amount = 0;
};

struct PongPod {
    uint32_t module_rev = 0;
    int64_t score = 0;
    uint32_t ticks = 0;
    int32_t multiplier = 1;
};

struct QueryStatsPod {
    uint32_t reserved = 0;
};

struct StatsReportPod {
    uint32_t entity_count = 0;
    int64_t first_hp = 0;
    int64_t first_sp = 0;
    int64_t first_combo = 0;
    int64_t last_hp = 0;
    int64_t last_sp = 0;
    int64_t last_combo = 0;
};

struct UnitRecordRev1 {
    int64_t hp = 0;
    int64_t sp = 0;
};

struct SnapshotRev1 {
    uint32_t magic = kStateMagic;
    uint32_t entity_count = 0;
    int64_t score = 0;
    uint32_t ticks = 0;
    UnitRecordRev1 units[kUnitCount]{};
};

struct UnitRecordRev2 {
    int64_t sp = 0;
    int64_t combo = 0;
    int64_t hp = 0;
};

struct SnapshotRev2 {
    uint32_t magic = kStateMagic;
    uint32_t entity_count = 0;
    int64_t score = 0;
    uint32_t ticks = 0;
    int32_t multiplier = 2;
    UnitRecordRev2 units[kUnitCount]{};
};

} // namespace test_contract
