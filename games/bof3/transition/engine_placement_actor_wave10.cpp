#include <bof3/domain/area/height_table.hpp>
#include <bof3/domain/memory_io.hpp>

#include "session_placement.h"

#include <cstring>

namespace {

using namespace bof3::domain;
using namespace bof3::domain::area;

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kScratchpadSelfOffset = 0x48u;
constexpr bof3::usize kGameCurrentOffset = 0x3F0u;
constexpr bof3::usize kGameWalkFlagsOffset = 0x3FEu;
constexpr bof3::usize kMemberStatusFieldFlagsOffset = 0x13Cu;
constexpr bof3::usize kMemberFacingOffset = 0x08u;
constexpr bof3::usize kActorHeightIntOffset = 0x3Eu;
constexpr bof3::u8 kActorAnimSkipState = 0x0Au;
constexpr bof3::u8 kActorScriptRunningFlag = 0x40u;
constexpr bof3::u8 kActorMoveModeNormal = 2u;
constexpr bof3::u8 kActorDirectionMask = 0x07u;
constexpr bof3::u8 kActorOppositeDirXor = 0x04u;
constexpr bof3::u16 kActorStepAsideThreshold = 0x1Fu;
constexpr bof3::usize kScratchpadStepFlagOffset = 0u;
constexpr bof3::usize kScratchpadInteractionFlagOffset = 3u;

using ActorCallback = void (*)(bof3::u8*);

extern "C" {
void* psx_host_ptr(bof3::u32 address);
bof3::i32 session_steps(void);
void session_phase_set(bof3::i32 value);
bof3::u8 Area_CellGetCode(bof3::i16 cell_x, bof3::i16 cell_y);
bof3::u8 Area_CellTestCorners(bof3::i32 x, bof3::i32 y, bof3::i32 flag, bof3::i32 code, bof3::u8 mask);
bof3::i32 Actor_FindInRange(bof3::i32 x, bof3::i32 y, bof3::i32 mode);
bof3::u8 Actor_StartMessage(bof3::u8* state);
void Actor_EndInteraction(bof3::u8* actor);
void Game_RunAreaAction(void);
void Actor_TryStepAside(bof3::u8* actor);
void Script_DispatchSelector(bof3::u8 dir);
void Script_AnimStepLoop(void);
void Script_AnimStepOnce(void);
bof3::i16 Area_HeightRead(bof3::i32 x, bof3::i32 y);
bof3::i32 Area_HeightReadStep(bof3::i32 x, bof3::i32 y, bof3::u8 mode);

extern bof3::u8 g_Game[];
extern bof3::u8 g_Actors[];
extern bof3::u8* g_CurrentActor;
extern const ActorCallback g_ActorModeHandlers[];
} // extern "C"

bof3::u8* get_scratch() noexcept {
    return static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
}

bof3::u8* get_self() noexcept {
    bof3::u8* self = nullptr;
    std::memcpy(static_cast<void*>(&self), static_cast<const void*>(get_scratch() + kScratchpadSelfOffset),
                sizeof(self));
    return self;
}

void set_self(bof3::u8* ptr) noexcept {
    std::memcpy(static_cast<void*>(get_scratch() + kScratchpadSelfOffset), static_cast<const void*>(&ptr), sizeof(ptr));
}

bof3::i32 placement_cell_code(void*, bof3::i32 x, bof3::i32 y) {
    return Area_CellGetCode(static_cast<bof3::i16>(x), static_cast<bof3::i16>(y));
}

bof3::i32 placement_cell_test_corners(void*, bof3::i32 x, bof3::i32 y, bof3::i32 flag, bof3::i32 code, bof3::u8 mask) {
    return Area_CellTestCorners(x, y, flag, code, mask);
}

bof3::i32 placement_height_read(void*, bof3::i32 x, bof3::i32 y) {
    return Area_HeightRead(x, y);
}

PlacementHeightStep placement_height_step(void*, bof3::i32 x, bof3::i32 y, bof3::u32 dir) {
    return PlacementHeightStep{
        Area_HeightReadStep(x, y, static_cast<bof3::u8>(dir)),
        get_scratch()[kScratchpadStepFlagOffset] != 0u ? 1 : 0,
    };
}

bof3::i32 placement_find_actor(void*, bof3::i32 x, bof3::i32 y, bof3::i32 mode) {
    return Actor_FindInRange(x, y, mode);
}

bof3::i32 placement_actor_height(void*) {
    return read_at<bof3::i16>(get_self(), kActorHeightIntOffset);
}

void placement_set_actor_height(void*, bof3::i32 height) {
    write_at<bof3::i16>(get_self(), kActorHeightIntOffset, static_cast<bof3::i16>(height));
}

bof3::i32 placement_field_flags(void*) {
    bof3::u8* current = nullptr;
    std::memcpy(static_cast<void*>(&current), static_cast<const void*>(g_Game + kGameCurrentOffset), sizeof(current));
    return current[kMemberStatusFieldFlagsOffset];
}

void step_actor_animation(bof3::u8* actor) {
    bof3::u8* const self = get_self();
    if (self[kActorVars3Offset] == kActorAnimSkipState) return;
    const bof3::u8 flags = actor[kActorInteractionFlagsOffset];
    if ((flags & kActorScriptRunningFlag) == 0u) {
        if ((flags & kActorIntMoving) != 0u) {
            Script_DispatchSelector(self[kActorDirectionOffset]);
            actor[kActorInteractionFlagsOffset] = static_cast<bof3::u8>(flags & ~kActorIntMoving);
        } else if ((self[kActorOptionFlagsOffset] & kActorOptWaitStream) == 0u) {
            const bof3::i32 extra = actor[kActorMoveModeOffset] < kActorMoveModeNormal
                                        ? 0
                                        : static_cast<bof3::i32>(actor[kActorMoveModeOffset]) - kActorMoveModeNormal;
            for (bof3::i32 j = 0; j <= extra; ++j) Script_AnimStepLoop();
        }
    } else if ((self[kActorOptionFlagsOffset] & kActorOptWaitStream) == 0u) {
        if ((self[kActorFlagsOffset] & kActorFlagStepMove) != 0u) {
            Script_AnimStepLoop();
        } else {
            Script_AnimStepOnce();
        }
    }
}

void handle_actor_script_request(bof3::u8* actor) {
    if (static_cast<bof3::i8>(Actor_StartMessage(actor + kActorInteractionFlagsOffset)) == 0 ||
        (actor[kActorOptionFlagsOffset] & kActorOptRouteLocked) != 0u) {
        return;
    }
    bof3::u8* const self = get_self();
    actor[kActorTargetDirOffset] = static_cast<bof3::u8>(self[kActorDirectionOffset] & kActorDirectionMask);
    if ((self[kActorOptionFlagsOffset] & kActorOptKeepFacing) == 0u) {
        self[kActorDirectionOffset] =
            static_cast<bof3::u8>((g_Game[kMemberFacingOffset] ^ kActorOppositeDirXor) & kActorDirectionMask);
    }
    Script_DispatchSelector(static_cast<bof3::u8>(self[kActorDirectionOffset] & kActorDirectionMask));
    if (self[kActorModeOffset] == kActorModeTurn) {
        actor[kActorTargetDirOffset] = static_cast<bof3::u8>(actor[kActorTargetDirOffset] | 1u);
    }
}

bool step_single_actor(bof3::u8* actor) {
    set_self(actor);
    g_CurrentActor = actor;
    if ((actor[kActorFlagsOffset] & kActorFlagInUse) == 0u) return false;
    get_scratch()[kScratchpadInteractionFlagOffset] = 0u;
    const bof3::u8 iflags = actor[kActorInteractionFlagsOffset];
    if (actor[kActorTimerOffset] == 0u && (iflags & kActorIntScriptPending) != 0u) {
        if ((iflags & kActorIntScriptRequest) != 0u) {
            handle_actor_script_request(actor);
        } else {
            Actor_EndInteraction(actor);
        }
    } else if ((g_CurrentActor[kActorInteractionFlagsOffset] & kActorIntPending) != 0u) {
        Game_RunAreaAction();
        return false;
    } else if (read_at<bof3::u16>(actor, kActorRoll90Offset) >= kActorStepAsideThreshold &&
               get_self()[kActorTimerOffset] == 0u) {
        Actor_TryStepAside(actor);
    } else {
        g_ActorModeHandlers[get_self()[kActorModeOffset]](actor);
    }
    return true;
}

} // namespace

extern "C" {

bof3::u8 Game_TestMapCells(bof3::i32 pos_x, bof3::i32 pos_y, bof3::i32 flag, bof3::i32 wanted_code,
                           bof3::u8 mask_cells) {
    const PlacementMapCells query{
        pos_x, pos_y, flag, wanted_code, mask_cells, nullptr, &placement_cell_code,
    };
    return session_placement_map_cells(&query);
}

bof3::i32 Game_TestPlacement(bof3::i32 pos_x, bof3::i32 pos_y, bof3::i32 probe_flag, bof3::i16 probe_range) {
    const PlacementProbe probe{
        pos_x,
        pos_y,
        probe_flag,
        probe_range,
        nullptr,
        &placement_cell_test_corners,
        &placement_height_read,
        &placement_height_step,
        &placement_find_actor,
        &placement_actor_height,
        &placement_set_actor_height,
        &placement_field_flags,
    };
    return session_test_placement(&probe);
}

bof3::i32 Actor_RunInteractions(void) {
    const bof3::i32 busy = read_at<bof3::u16>(g_Game, kGameWalkFlagsOffset) & kWalkLeaderSwitchActive;
    if (busy != 0) return busy;
    for (bof3::usize i = 0u; i < kEntityMax; ++i) {
        bof3::u8* const actor = g_Actors + i * kActorStride;
        if (step_single_actor(actor)) step_actor_animation(actor);
    }
    const bof3::i32 result = session_steps();
    session_phase_set(result);
    return result;
}

} // extern "C"
