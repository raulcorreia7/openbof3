#pragma once

#include <bof3/story_bindings.hpp>

#include "session_cedar.h"

#include <iterator>

namespace bof3::transition {

inline CedarUpdate dispatch_cedar(const StoryBindings& controls, CedarInput input) {
    using Stage = CedarScene::Stage;
    using Cue = CedarScene::Cue;
    constexpr Stage stages[]{Stage::EnterWoods, Stage::EnterCabin,  Stage::EnterMap,    Stage::Arrival,
                             Stage::Waking,     Stage::EnterMcNeil, Stage::EnterFarm,   Stage::OpeningParty,
                             Stage::FarmParty,  Stage::Ambush,      Stage::AmbushInput, Stage::AmbushSpawned,
                             Stage::Plate};
    auto& scene = *controls.cedar;
    scene.state = {input.phase, input.request, input.route, input.signal};
    const auto cue = controls.advance_cedar(
        scene, {stages[input.stage], input.complete != 0, input.idle != 0, input.moving != 0, input.invited != 0,
                input.next_tick, input.pressed != 0, input.actor_busy != 0, input.rei_leads != 0, input.message != 0});
    constexpr CedarCue cues[]{CEDAR_IDLE,       CEDAR_BEGIN,    CEDAR_SHOW,         CEDAR_REVISIT,    CEDAR_BEAM,
                              CEDAR_REVEAL,     CEDAR_WORLD,    CEDAR_TREE,         CEDAR_PAN,        CEDAR_HOME,
                              CEDAR_BEDSIDE,    CEDAR_DOORWAY,  CEDAR_DREAM,        CEDAR_FLASH,      CEDAR_FADE,
                              CEDAR_MORNING,    CEDAR_OUTSIDE,  CEDAR_CONTROL,      CEDAR_VISIT,      CEDAR_CLEAR_FARM,
                              CEDAR_RECRUIT,    CEDAR_ASSEMBLE, CEDAR_AMBUSH_START, CEDAR_LIFT,       CEDAR_SETTLE,
                              CEDAR_PROMPT,     CEDAR_SIGNAL,   CEDAR_AMBUSH_READY, CEDAR_ROAD_PARTY, CEDAR_TRACK,
                              CEDAR_FIRST_SHOT, CEDAR_THEME,    CEDAR_SHOT,         CEDAR_LAST_SHOT,  CEDAR_LOCK,
                              CEDAR_AMBUSH_END, CEDAR_LOCKED,   CEDAR_PICK_LOCK,    CEDAR_RETURN,     CEDAR_UNLOCK,
                              CEDAR_ENTER_HUT,  CEDAR_INSIDE,   CEDAR_AWARD};
    static_assert(std::size(cues) == Cue::Award + 1);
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
            cue.lineup.rei,
            cue.offset,
            cue.tick,
            cue.speed,
            cue.angle.pitch,
            cue.angle.roll,
            cue.plates};
}

} // namespace bof3::transition
