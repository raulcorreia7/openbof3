#include <bof3/combat_formulas.hpp>
#include <bof3/progression.hpp>

#include "session_combat.h"
#include "session_progression.h"

#include <cstdint>

namespace {
const bof3::Progression& rules() {
    return session_combat().progression;
}
} // namespace

extern "C" {
int session_progression_add_capped_stat(unsigned short* value, int delta, unsigned provider_cap) {
    if (!value) return 0;
    std::uint16_t current = *value;
    const auto result = rules().add_capped_stat(current, delta, provider_cap);
    *value = static_cast<unsigned short>(current);
    return static_cast<int>(result);
}

int session_progression_add_stat(unsigned short* value, int change, unsigned provider_cap) {
    if (!value) return 0;
    std::uint16_t current = *value;
    const auto result = rules().add_stat(current, change, provider_cap);
    *value = static_cast<unsigned short>(current);
    return static_cast<int>(result);
}

unsigned short session_progression_gain_hp(unsigned short current, int gain, unsigned provider_cap) {
    return static_cast<unsigned short>(rules().gain_hp(current, gain, provider_cap));
}

unsigned short session_progression_gain_ap(unsigned short current, int gain, unsigned provider_cap) {
    return static_cast<unsigned short>(rules().gain_ap(current, gain, provider_cap));
}

unsigned short session_progression_gain_stat(unsigned short current, int gain, unsigned provider_cap) {
    return static_cast<unsigned short>(rules().gain_stat(current, gain, provider_cap));
}

unsigned short session_progression_scale_stat(int stat, int percent, unsigned provider_cap) {
    return static_cast<unsigned short>(rules().scale_stat(stat, percent, provider_cap));
}

unsigned short session_progression_clamp_stat(unsigned value, unsigned provider_cap) {
    return static_cast<unsigned short>(rules().clamp_stat(value, provider_cap));
}
}
