#pragma once

// Minimal public battle contract types (zero filesystem/fstream/cstdio includes).

#include <bof3/assets/schema/types.hpp>

#include <array>

namespace bof3::battle {

inline constexpr usize kFormationCount = 6u;
inline constexpr usize kMaxPartySlots = 3u;

enum class FormationId : u8 {
    Normal = 0,
    Attack = 1,
    Defense = 2,
    Chain = 3,
    Magic = 4,
    Refuge = 5,
};

struct FormationLayout3D {
    std::array<f32, kMaxPartySlots> offset_x{};
    std::array<f32, kMaxPartySlots> offset_z{};
    std::array<u8, kMaxPartySlots> target_weights{};
    i8 slot0_pwr_pct = 0;
    i8 slot0_def_pct = 0;
    i8 slot2_int_pct = 0;
    i8 front_int_pct = 0;
    i8 party_agl_pct = 0;
    i8 party_def_pct = 0;
    i8 incoming_dmg_pct = 0;
    bool chain_slot0_agility = false;
    bool double_slot0_reprisal = false;
};

} // namespace bof3::battle
