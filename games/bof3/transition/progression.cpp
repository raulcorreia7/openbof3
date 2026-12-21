#include <bof3/combat_formulas.hpp>
#include <bof3/progression.hpp>
#include <bof3/types.hpp>

#include "session_combat.h"
#include "session_progression.h"

using bof3::u16;

namespace {
const bof3::Progression& rules() {
    return session_combat().progression;
}
} // namespace

extern "C" {
bof3::i32 session_progression_add_capped_stat(bof3::u16* value, bof3::i32 delta, bof3::u32 provider_cap) {
    if (!value) return 0;
    u16 current = *value;
    const auto result = rules().add_capped_stat(current, delta, provider_cap);
    *value = static_cast<bof3::u16>(current);
    return static_cast<bof3::i32>(result);
}

bof3::i32 session_progression_add_stat(bof3::u16* value, bof3::i32 change, bof3::u32 provider_cap) {
    if (!value) return 0;
    u16 current = *value;
    const auto result = rules().add_stat(current, change, provider_cap);
    *value = static_cast<bof3::u16>(current);
    return static_cast<bof3::i32>(result);
}

bof3::u16 session_progression_gain_hp(bof3::u16 current, bof3::i32 gain, bof3::u32 provider_cap) {
    return static_cast<bof3::u16>(rules().gain_hp(current, gain, provider_cap));
}

bof3::u16 session_progression_gain_ap(bof3::u16 current, bof3::i32 gain, bof3::u32 provider_cap) {
    return static_cast<bof3::u16>(rules().gain_ap(current, gain, provider_cap));
}

bof3::u16 session_progression_gain_stat(bof3::u16 current, bof3::i32 gain, bof3::u32 provider_cap) {
    return static_cast<bof3::u16>(rules().gain_stat(current, gain, provider_cap));
}

bof3::u16 session_progression_scale_stat(bof3::i32 stat, bof3::i32 percent, bof3::u32 provider_cap) {
    return static_cast<bof3::u16>(rules().scale_stat(stat, percent, provider_cap));
}

bof3::u16 session_progression_clamp_stat(bof3::u32 value, bof3::u32 provider_cap) {
    return static_cast<bof3::u16>(rules().clamp_stat(value, provider_cap));
}
}
