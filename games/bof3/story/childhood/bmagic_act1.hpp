#pragma once

// [bof3:bmagic.childhood] Source: BMAGIC (emi/bmagic/magic001..021 :: magic001..magic021, magic020_WhelpBreath)
// Act 1 retail bmagic spell overlay handlers (magic001..magic025) using PsxPrimEmitter.
// Covers all 14 Act 1 decomp overlays: magic001, magic002, magic003, magic004, magic006,
// magic008, magic009, magic010, magic012, magic013, magic015, magic017, magic020 (Whelp Breath),
// magic021.

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/data/bmagic_prim_emitter.hpp>
#include <bof3/systems/battle/bmagic_rules.hpp>

#include <array>
#include <optional>
#include <span>

namespace bof3::story::spells {

using ::core::i16;
using ::core::u16;
using ::core::u8;
inline constexpr u16 kMagicIdFlare = 1u;         // magic001
inline constexpr u16 kMagicIdFrost = 2u;         // magic002
inline constexpr u16 kMagicIdJolt = 3u;          // magic003
inline constexpr u16 kMagicIdElementStrike = 4u; // magic004
inline constexpr u16 kMagicIdHeal = 6u;          // magic006
inline constexpr u16 kMagicIdVitalize = 8u;      // magic008
inline constexpr u16 kMagicIdChlorine = 9u;      // magic009
inline constexpr u16 kMagicIdPurify = 10u;       // magic010
inline constexpr u16 kMagicIdBuff = 12u;         // magic012
inline constexpr u16 kMagicIdSnapWave = 13u;     // magic013
inline constexpr u16 kMagicIdRevive = 15u;       // magic015
inline constexpr u16 kMagicIdEbonfire = 17u;     // magic017
inline constexpr u16 kMagicIdWhelpBreath = 20u;  // magic020
inline constexpr u16 kMagicIdProtect = 21u;      // magic021

struct BMagicSpellDesc {
    u16 magic_id = 0u;
    cstr name = "";
    u16 total_ticks = 30u;
    u16 impact_tick = 15u;
    AbrMode blend_mode = AbrMode::Additive;
    bool emits_palette_fade = false;
    bool is_whelp_breath = false;
};

struct BMagicExecutionState {
    u16 magic_id = 0u;
    u16 tick = 0u;
    i16 origin_x = 160;
    i16 origin_y = 120;
    i16 target_x = 220;
    i16 target_y = 110;
    bool impact_fired = false;
    bool finished = false;
    WhelpBreath::Stream whelp_stream{};
    u8 fade_count = BMagicRules::kPaletteFadeFrames;
    u8 fade_mode = 0u;
};

class ChildhoodSpells {
public:
    [[nodiscard]] static std::optional<BMagicSpellDesc> Find(u16 magic_id) noexcept;
    [[nodiscard]] static std::span<const BMagicSpellDesc> AllSpells() noexcept;

    static void Begin(BMagicExecutionState& state, u16 magic_id, i16 origin_x, i16 origin_y, i16 target_x,
                      i16 target_y) noexcept;

    // Advances one 30 Hz battle tick and emits PSX primitives into `emitter`.
    // Returns true on the exact tick when spell impact/damage should be applied.
    [[nodiscard]] static bool StepTick(BMagicExecutionState& state, PsxPrimEmitter& emitter);
};

using SpellRegistry = ChildhoodSpells;

} // namespace bof3::story::spells
