#pragma once

#include <bof3/camera_orbit.hpp>
#include <bof3/encounter_pacing.hpp>
#include <bof3/field_controls.hpp>
#include <bof3/field_motion.hpp>
#include <bof3/roster.hpp>

#include <tuple>

namespace bof3 {

struct FieldBindings {
    CameraOrbit* orbit{};
    CameraOrbit::Effect (*advance_orbit)(CameraOrbit&, CameraOrbit::Range, CameraOrbit::Input) noexcept =
        [](CameraOrbit& orbit, CameraOrbit::Range range, CameraOrbit::Input input) noexcept {
            return orbit.advance(range, input);
        };
    const PartyRoster* roster{};
    const FieldControls* rules{};
    EncounterPacing::Progress* pace{};
    TurnRamps* turns{};
    WalkingParty walkers{};

    [[nodiscard]] auto resources(this auto& self) noexcept {
        return std::tie(self.orbit, self.roster, self.rules, self.pace, self.turns);
    }

    [[nodiscard]] bool valid() const noexcept {
        return orbit && advance_orbit && roster && roster->valid() && pace && rules && rules->valid() && turns &&
               walkers.valid();
    }
};

} // namespace bof3
