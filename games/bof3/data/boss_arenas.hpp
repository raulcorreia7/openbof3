#pragma once

#include <engine/core/scalars.hpp>

#include <array>

namespace bof3::data {
using ::core::i16;
using ::core::i32;
using ::core::u16;
using ::core::u32;

// Scripted actors can start outside the battlefield and walk on during the skipped intro.
struct BossStage {
    i32 dx;
    i32 dz;
    static constexpr i32 kAnchorDistance = 5;
    static constexpr i32 kMaxRadius = 8;
};

inline constexpr std::array<BossStage, 4> kBossStages{{{2, 0}, {0, 2}, {-2, 0}, {0, -2}}};

struct BossHomeArea {
    u16 encounter_id = 0u;
    u16 area_id = 0u;
    i16 x = -1;
    i16 z = -1;
    i32 encounter_x_fixed = 0;
    i32 encounter_y_fixed = 0;
    i32 camera_x_fixed = 0;
    i32 camera_y_fixed = 0;
    i16 camera_offset_y = 0;
    bool preserve_camera = false;
};

// Maps scripted encounters to their disc areas carrying PSX_ARENA_ENCOUNTER
// formations, enemy stats, and type-7 battle sprite records, with party stand coordinates,
// canonical Q16.16 trigger origins, optional retail pre-entry camera scroll targets, and
// signed g_AreaCameraOffsetY values from encounter_table.json (never written to angle.vz).
inline constexpr auto kBossHomeAreas = std::to_array<BossHomeArea>({
    {1u, 24u, 100, 13, 0x640000, 0x0D0000, 0, 0, 0, false},                  // Gary & Mogu (Dauna Mine Whelp)
    {2u, 23u, 30, 26, 0x1E0000, 0x1A0000, 0, 0, 0, false},                   // Nue (Mt. Glaus)
    {3u, 22u, 63, 50, 0x3F0000, 0x320000, 0, 0, 0, false},                   // Nue (Cave)
    {4u, 24u, 22, 20, 0x160000, 0x140000, 0, 0, 0, false},                   // Miner & Engineer
    {5u, 24u, 145, 27, 0x918000, 0x1B0000, 0, 0, 0, false},                  // Engineer & Foreman
    {6u, 24u, 166, 21, 0xA60000, 0x158000, 0, 0, 0, false},                  // Miner & Foreman
    {7u, 2u, 44, 35, 0x2C0000, 0x230000, 0x2F0000, 0x230000, 0, false},      // Worker & Operator (area002 route 1)
    {8u, 27u, 32, 38, 0x200000, 0x260000, 0, 0, 0, true},                    // Torast (McNeil Manor, preserved)
    {9u, 27u, 5, 55, 0x050000, 0x370000, 0, 0, 0, false},                    // Kassen
    {10u, 27u, 16, 7, 0x100000, 0x070000, 0, 0, 0, false},                   // Galtel
    {11u, 27u, 59, 72, 0x3B0000, 0x488000, 0, 0, 0, false},                  // Doksen
    {12u, 28u, 28, 91, 0x1C0000, 0x5B0000, 0, 0, 0, false},                  // Amalgam (McNeil Manor Roof)
    {13u, 11u, 30, 17, 0x1E0000, 0x110000, 0, 0, 0, false},                  // Balio & Sunder (Capture)
    {14u, 26u, 7, 14, 0x070000, 0x0E0000, 0, 0, 0, false},                   // Rocky (McNeil Courtyard)
    {15u, 26u, 64, 39, 0x400000, 0x278000, 0, 0, 0, false},                  // Pooch (McNeil Courtyard)
    {16u, 41u, 92, 7, 0x5C0000, 0x070000, 0, 0, 0, false},                   // Balio & Sunder (Rescue)
    {17u, 52u, 62, 32, 0x3E0000, 0x200000, 0, 0, 0, false},                  // Mutant (Dump)
    {18u, 79u, 195, 14, 0xC30000, 0x0E0000, 0, 0, 100, false},               // Contest Claw
    {19u, 79u, 195, 14, 0xC30000, 0x0E0000, 0, 0, 100, false},               // Contest Cawer
    {20u, 79u, 195, 14, 0xC30000, 0x0E0000, 0, 0, 100, false},               // Contest Patrio
    {21u, 81u, 197, 14, 0xC50000, 0x0E0000, 0, 0, 100, false},               // Contest Emitai
    {22u, 80u, 198, 15, 0xC60000, 0x0F8000, 0, 0, 0, false},                 // Contest Garr
    {23u, 67u, 29, 29, 0x1D0000, 0x1D0000, 0, 0, 0, false},                  // Bully (Maekyss Gorge)
    {24u, 67u, 29, 29, 0x1D0000, 0x1D0000, 0, 0, 0, false},                  // Stallion (Maekyss Gorge)
    {25u, 92u, 25, 65, 0x190000, 0x410000, 0x190000, 0x3D0000, 0, false},    // Beyd Training 1 (area092 route 1)
    {26u, 92u, 25, 65, 0x190000, 0x410000, 0, 0, 0, false},                  // Beyd Training 2
    {27u, 92u, 29, 62, 0x1D0000, 0x3E0000, 0, 0, 0, false},                  // Beyd Zig Duel
    {28u, 77u, 46, 6, 0x2E0000, 0x060000, 0x298000, 0x048000, 229, false},   // Gazer (area077 cam script 1)
    {29u, 175u, 36, 28, 0x240000, 0x1C8000, 0, 0, 0, false},                 // Dolphin (Fairy Village)
    {30u, 103u, 74, 34, 0x4A0000, 0x220000, 0x4B0000, 0x1C0000, 142, false}, // Gisshan (area103 route 0)
    {31u, 85u, 37, 65, 0x258000, 0x410000, 0, 0, 0, true},                   // Garr (Angel Tower, preserved)
    {32u, 108u, 28, 65, 0x1C8000, 0x418000, 0, 0, 0, false},                 // Dragon Zombie (Dauna Mine)
    {33u, 35u, 67, 56, 0x430000, 0x380000, 0x3F0000, 0x370000, 0, false},    // Weretiger (area035 cam script 0)
    {34u, 43u, 21, 25, 0x150000, 0x190000, 0, 0, 0, false},                  // Mikba (Checkpoint)
    {35u, 120u, 37, 116, 0x250000, 0x748000, 0x220000, 0x748000, 96, false}, // Gaist (area120 cam script 1)
    {36u, 75u, 34, 26, 0x220000, 0x1A8000, 0, 0, 45, true},                  // Angler (Steel Beach, preserved)
    {37u, 144u, 40, 29, 0x288000, 0x1D8000, 0x240000, 0x1C8000, 48, false},  // Elder (scena13:178-179)
    {38u, 134u, 52, 37, 0x348000, 0x258000, 0, 0, 180, false},               // Ammonite (Black Ship)
    {39u, 158u, 7, 24, 0x078000, 0x180000, 0x070000, 0x138000, 0, false},    // Sample 1 (g_SampleEncounters[0])
    {40u, 159u, 7, 24, 0x070000, 0x180000, 0x050000, 0x140000, 0, false},    // Sample 2 (g_SampleEncounters[1])
    {41u, 160u, 33, 10, 0x210000, 0x0A0000, 0x1F8000, 0x058000, 40, false},  // Sample 3 (g_SampleEncounters[2])
    {42u, 161u, 35, 12, 0x238000, 0x0C0000, 0x218000, 0x070000, 0, false},   // Sample 4 (g_SampleEncounters[3])
    {43u, 162u, 12, 19, 0x0C0000, 0x138000, 0x080000, 0x138000, 0, false},   // Sample 5 (g_SampleEncounters[4])
    {44u, 162u, 36, 10, 0x240000, 0x0A0000, 0x200000, 0x090000, 132, false}, // Sample 6 (g_SampleEncounters[5])
    {45u, 163u, 7, 22, 0x070000, 0x160000, 0x060000, 0x108000, 0, false},    // Sample 7 (g_SampleEncounters[6])
    {46u, 164u, 7, 22, 0x070000, 0x160000, 0x058000, 0x120000, 0, false},    // Sample 8 (g_SampleEncounters[7])
    {47u, 165u, 38, 7, 0x260000, 0x078000, 0x220000, 0x068000, 126, false},  // Sample 9 (g_SampleEncounters[8])
    {48u, 166u, 7, 24, 0x078000, 0x180000, 0x078000, 0x140000, 30, false},   // Sample 10 (g_SampleEncounters[9])
    {49u, 196u, 24, 22, 0x188000, 0x168000, 0, 0, 45, false},                // Manmo (Desert)
    {50u, 197u, 11, 114, 0x0B8000, 0x728000, 0, 0, 0, false},                // Chimera (Myria Station)
    {51u, 142u, 44, 39, 0x2C8000, 0x278000, 0, 0, 62, false},                // Arwan (Ryu Dream)
    {52u, 172u, 37, 39, 0x258000, 0x278000, 0, 0, 0, false},                 // Dragon Lord (Eden)
    {53u, 119u, 13, 52, 0x0D8000, 0x348000, 0, 0, 0, false},                 // Huge Slug
    {54u, 119u, 14, 14, 0x0E8000, 0x0E8000, 0, 0, 33, false},                // Shroom (Hidden Factory)
    {55u, 198u, 23, 18, 0x170000, 0x120000, 0, 0, 230, false},               // Myria (Myria Station)
});
// The encounter ID selects both the boss overlay and its area-specific enemy data.
// Slot zero is reserved for ordinary encounters.
static_assert([] {
    for (u32 i = 0u; i < kBossHomeAreas.size(); ++i) {
        if (kBossHomeAreas[i].encounter_id != i + 1u || kBossHomeAreas[i].area_id == 0u) return false;
    }
    return true;
}());

[[nodiscard]] constexpr const BossHomeArea* FindBossHomeArea(u32 encounter_id) noexcept {
    if (encounter_id == 0u || encounter_id > kBossHomeAreas.size()) return nullptr;
    return &kBossHomeAreas[encounter_id - 1u];
}

} // namespace bof3::data
