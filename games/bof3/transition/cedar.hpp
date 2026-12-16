#pragma once

#include <bof3/session.hpp>

#include "session_cedar.h"

#include <iterator>

namespace bof3::transition {

inline CedarUpdate dispatch_cedar(const SessionControls& controls, CedarInput input) {
    using Stage = CedarScene::Stage;
    using Cue = CedarScene::Cue;
    constexpr Stage stages[]{Stage::EnterWoods,  Stage::EnterCabin, Stage::EnterMap,     Stage::Arrival,  Stage::Waking,
                             Stage::EnterMcNeil, Stage::EnterFarm,  Stage::OpeningParty, Stage::FarmParty};
    auto& scene = *controls.cedar;
    scene.state = {input.phase, input.request, input.route, input.signal};
    const auto cue = controls.advance_cedar(
        scene, {stages[input.stage], input.complete != 0, input.idle != 0, input.moving != 0, input.invited != 0});
    constexpr CedarCue cues[]{CEDAR_IDLE,  CEDAR_BEGIN,      CEDAR_SHOW,    CEDAR_REVISIT, CEDAR_BEAM,    CEDAR_REVEAL,
                              CEDAR_WORLD, CEDAR_TREE,       CEDAR_PAN,     CEDAR_HOME,    CEDAR_BEDSIDE, CEDAR_DOORWAY,
                              CEDAR_DREAM, CEDAR_FLASH,      CEDAR_FADE,    CEDAR_MORNING, CEDAR_OUTSIDE, CEDAR_CONTROL,
                              CEDAR_VISIT, CEDAR_CLEAR_FARM, CEDAR_RECRUIT, CEDAR_ASSEMBLE};
    static_assert(std::size(cues) == Cue::Assemble + 1);
    return {scene.state.phase,
            scene.state.request,
            scene.state.route,
            scene.state.signal,
            cue.target.x,
            cue.target.y,
            cues[cue.kind],
            cue.lineup.leader == CedarScene::Lineup::Ryu::Pajamas,
            cue.lineup.release_whelp,
            cue.lineup.teepo,
            cue.lineup.rei};
}

} // namespace bof3::transition
