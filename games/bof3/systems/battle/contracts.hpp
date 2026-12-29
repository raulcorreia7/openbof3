#pragma once

// Minimal public battle contract types (zero filesystem/fstream/cstdio includes).

#include <bof3/assets/schema/types.hpp>

#include <array>

namespace bof3::battle {

inline constexpr usize kFormationCount = 6u;
inline constexpr usize kClassicPartySlots = 3u;
inline constexpr usize kMaxPartySlots = kClassicPartySlots;

enum class BattleHudLayout : u8 {
    ClassicRow = 0,
    Guardian2Plus1 = 1,
};

enum class FormationId : u8 {
    Normal = 0,
    Attack = 1,
    Defense = 2,
    Chain = 3,
    Magic = 4,
    Refuge = 5,
};

struct FormationLayout3D {
    std::array<f32, kClassicPartySlots> offset_x{};
    std::array<f32, kClassicPartySlots> offset_z{};
    std::array<u8, kClassicPartySlots> target_weights{};
    i8 slot0_pwr_pct = 0;
    i8 slot0_def_pct = 0;
    i8 slot2_int_pct = 0;
    i8 front_int_pct = 0;
    i8 party_agl_pct = 0;
    i8 party_def_pct = 0;
    i8 incoming_dmg_pct = 0;
    bool chain_slot0_agility = false;
    bool double_slot0_reprisal = false;

    [[nodiscard]] constexpr f32 MemberOffsetX(usize slot) const noexcept {
        if (slot < kClassicPartySlots) return offset_x[slot];
        const usize extra = slot - kClassicPartySlots;
        constexpr f32 kBackRowStepX = 0.6f;
        return (extra % 2u == 0u ? -1.0f : 1.0f) * kBackRowStepX * static_cast<f32>((extra / 2u) + 1u);
    }

    [[nodiscard]] constexpr f32 MemberOffsetZ(usize slot) const noexcept {
        if (slot < kClassicPartySlots) return offset_z[slot];
        constexpr f32 kBackRowDepthStepZ = 0.9f;
        const usize row = (slot / kClassicPartySlots);
        return offset_z[slot % kClassicPartySlots] + static_cast<f32>(row) * kBackRowDepthStepZ;
    }

    [[nodiscard]] constexpr u8 MemberTargetWeight(usize slot) const noexcept {
        return target_weights[slot < kClassicPartySlots ? slot : (kClassicPartySlots - 1u)];
    }
};

} // namespace bof3::battle
