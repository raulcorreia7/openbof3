#include <bof3/systems/battle/encounter_pacing.hpp>

#include <algorithm>
#include <limits>

namespace bof3 {

// --- EncounterPacing ---

bool EncounterPacing::DefaultContains(Zone zone, u32 x, u32 y) noexcept {
    return zone.left <= x && x <= zone.right && zone.top <= y && y <= zone.bottom;
}

EncounterPacing::Threshold EncounterPacing::DefaultArm(u32 base, u32 cap, u32 previous, bool keep,
                                                       Providers providers) {
    if (!base) return {};
    if (keep && previous) return {std::min(base, previous)};
    u32 steps = base + std::min(cap, providers.random(providers.ctx));
    const u32 count = providers.party_size(providers.ctx);
    const auto worn = [&](bool mantle) {
        for (u32 i = 0; i < count; ++i) {
            if (providers.equipped(providers.ctx, i, mantle)) return true;
        }
        return false;
    };
    if (worn(true)) steps *= 2;
    return {steps, worn(false)};
}

u32 EncounterPacing::DefaultDistance(u32 steps, bool running) noexcept {
    return running ? steps : static_cast<u32>(u64{steps} * kWalkDistanceNumerator / kWalkDistanceDenominator);
}

EncounterPacing::Route EncounterPacing::DefaultRoute(Approach a, i32 last_draw) noexcept {
    if (a.distance < a.threshold || a.blocked || a.hidden || (!a.on_map && a.draw_time > last_draw)) return Route::Wait;
    return a.on_map ? Route::World : Route::Field;
}

u32 EncounterPacing::ScaledDistance(u32 value) const noexcept {
    if (percent == kDefaultPercent) return value;
    if (percent == 0u) return 0u;
    const auto scaled = static_cast<u64>(value) * percent / kDefaultPercent;
    return static_cast<u32>(std::min<u64>(scaled, std::numeric_limits<u32>::max()));
}

u32 EncounterPacing::FinalDistance(u32 steps, bool running) const noexcept {
    const u32 scaled = ScaledDistance(distance(steps, running));
    if (percent == 0u) return 0u;
    return distance_modifier.Modulate(scaled, running);
}

} // namespace bof3
