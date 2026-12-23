#include "scena11_shisu.hpp"

namespace bof3::story::early_adult {
namespace {

using namespace domain::scenario;

constexpr u32 kFlagBitMask = 63u;
constexpr u8 kSubHuntDone = 0x32u;
constexpr u8 kSubHuntSeed = 5u;
constexpr u8 kSubHuntSeedDone = 6u;
constexpr u8 kSubHuntHorseradish = 0x14u;
constexpr u8 kSubHuntHorseradishWait = 0x15u;
constexpr u32 kSeHuntPickup = 6u;
constexpr u8 kSubCafeWait9 = 3u;
constexpr u8 kSubCafeBranch = 4u;
constexpr u8 kSubCafeWaitMsg = 5u;
constexpr u8 kSubCafeSpawn = 6u;
constexpr u8 kVarCafeCue3 = 3u;
constexpr u8 kVarCafeCue5 = 5u;
constexpr u8 kVarCafeCue9 = 9u;
constexpr u8 kVarCafeCue14 = 0x14u;
constexpr i32 kCafePresetEnd = 3;
constexpr i32 kSeqFadeLevel = 4;
constexpr i32 kSeqFadeTicks = 0x1E;
constexpr i32 kCafeCoordX = 0x300000;
constexpr i32 kCafeCoordY = 0x198000;
constexpr u8 kPrevCafe = 0x7Du;
constexpr u8 kActorTypeCafeNpc = 0x8Cu;
constexpr u8 kSubMarinerFinish = 6u;
constexpr u8 kVarMarinerDone = 4u;
constexpr i32 kMarinerCoordX = 0x240000;
constexpr i32 kMarinerCoordY = 0x250000;
constexpr i32 kMarinerCamOffsetZ = -0x500;
constexpr i32 kMarinerCam1AngleX = -0x1A2;
constexpr u8 kMarinerCam1Layer = 4u;
constexpr i32 kMarinerCam2AngleX = -0x2AA;
constexpr u8 kMarinerCam2Layer = 0xFFu;
constexpr u32 kTreeDropMask = 0x0Fu;
constexpr u8 kTreeDropSting = 2u;
constexpr u8 kTreeDropSeed = 5u;
constexpr i32 kBeachArriveMaxY = 22;
constexpr u8 kBeachArrivedSub = 0x3Cu;
constexpr u8 kBeachEastSub = 0x32u;

[[nodiscard]] bool HasFlag(u64 flags, u32 bit) noexcept {
    return ((flags >> (bit & kFlagBitMask)) & 1u) != 0u;
}

void StepIngredientTreeRoll(Host& h, const ShisuChapterOps& ops) noexcept {
    if (h.lead_char_id(h.user) != kCharPecoId) {
        h.cursor->sub_step = kSubHuntDone;
        return;
    }
    if (h.find_free_spawned(h.user) == kSlotNone) return;
    const TreeDropOutcome outcome = RollTreeDrop(ops.roll_tree_drop ? ops.roll_tree_drop(h.user) : 0u);
    if (outcome == TreeDropOutcome::CaterpillarSting)
        h.cursor->sub_step = 1u;
    else if (outcome == TreeDropOutcome::ShalySeed)
        h.cursor->sub_step = kSubHuntSeed;
    else
        h.cursor->sub_step = kSubHuntDone;
}

void StepIngredientHuntLate(Host& h, const ShisuChapterOps& ops) noexcept {
    if (h.cursor->sub_step == kSubHuntHorseradish) {
        if (h.lead_char_id(h.user) != kCharRyuAdult) {
            h.cursor->sub_step = kSubHuntDone;
            return;
        }
        h.play_se(h.user, kSeHuntPickup);
        WaitMessage(h, kMsgHorseradishFound, kSubHuntHorseradishWait);
    } else if (h.cursor->sub_step == kSubHuntHorseradishWait && h.game_request(h.user) != kRequestMessage) {
        if (ops.add_item) ops.add_item(h.user, kItemCategoryItem, kItemHorseradish, kHorseradishRewardCount);
        h.cursor->sub_step = kSubHuntDone;
    } else if (h.cursor->sub_step == kSubHuntDone) {
        FinishScriptAndReset(h, true);
    }
}

void StepIngredientHunt(Host& h, const ShisuChapterOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubHuntHorseradish) {
        StepIngredientHuntLate(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        StepIngredientTreeRoll(h, ops);
        break;
    case 1u:
        if (ops.damage_peco_hp) ops.damage_peco_hp(h.user, 1u);
        h.set_game_request(h.user, kRequestMessage);
        h.cursor->sub_step = 2u;
        break;
    case 2u:
    case kSubHuntSeedDone:
        if (h.game_request(h.user) != kRequestMessage) {
            if (h.cursor->sub_step == kSubHuntSeedDone) h.play_se(h.user, kSeHuntPickup);
            h.cursor->sub_step = kSubHuntDone;
        }
        break;
    case kSubHuntSeed: {
        const u8 added =
            ops.add_item ? ops.add_item(h.user, kItemCategoryItem, kItemShalySeed, kShalySeedRewardCount) : 1u;
        WaitMessage(h, added != 0u ? kMsgShalySeedFound : 0u, added != 0u ? kSubHuntSeedDone : u8{2u});
        break;
    }
    default:
        break;
    }
}

void StepCafeLate(Host& h, const ShisuChapterOps& ops) noexcept {
    if (h.cursor->sub_step == kSubCafeBranch) {
        if (h.vars->bytes[0] == kVarCafeCue3) {
            h.setup_party(h.user, kCafePresetEnd);
            h.cursor->sub_step = 2u;
        } else if (h.vars->bytes[0] == kVarCafeCue14) {
            h.cursor->sub_step = kSubCafeWaitMsg;
        }
    } else if (h.cursor->sub_step == kSubCafeWaitMsg) {
        if (h.game_request(h.user) != kRequestMessage) h.cursor->sub_step = kSubCafeSpawn;
    } else if (h.cursor->sub_step == kSubCafeSpawn) {
        if (ops.spawn_typed_actor) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) ops.spawn_typed_actor(h.user, slot, kActorTypeCafeNpc);
        }
        FinishScriptAndReset(h, true);
    }
}

void StepCafe(Host& h, const ShisuChapterOps& ops) noexcept {
    if (h.cursor->sub_step >= kSubCafeBranch) {
        StepCafeLate(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.vars->bytes[0] = 1u;
            h.setup_party(h.user, 1);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == kVarCafeCue3) {
            h.vars->bytes[0] = 0u;
            h.seq_fade_out(h.user, 0, 0, kSeqFadeLevel, kSeqFadeTicks);
            h.set_flag(h.user, kFlagCafeDone);
            h.area_change(h.user, static_cast<i32>(kAreaCafe), kCafeCoordX, kCafeCoordY,
                          kAreaEntryLoad | kFacingUpRight);
            h.set_prev_selection(h.user, kPrevCafe);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == kVarCafeCue5) h.cursor->sub_step = kSubCafeWait9;
        break;
    case kSubCafeWait9:
        if (h.vars->bytes[0] == kVarCafeCue9) h.cursor->sub_step = kSubCafeBranch;
        break;
    default:
        break;
    }
}

void StepMarinerVoyage(Host& h, const ShisuChapterOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.set_flag(h.user, kFlagMarinerVoyage);
        h.area_change(h.user, static_cast<i32>(kAreaLegendaryMarinerHut), kMarinerCoordX, kMarinerCoordY,
                      kAreaEntryLoad);
        h.cursor->sub_step = 1u;
        break;
    case 1u: {
        h.start_scroll(h.user, 0);
        if (ops.set_camera_offset_z_half_delta) ops.set_camera_offset_z_half_delta(h.user, kMarinerCamOffsetZ);
        const u8 slot = h.find_free_spawned(h.user);
        if (slot != kSlotNone && ops.spawn_cam_spec) {
            ops.spawn_cam_spec(h.user, slot, {kMarinerCam1AngleX, 0, kAngle45, kMarinerCam1Layer});
            h.cursor->sub_step = 2u;
        }
        break;
    }
    case 2u:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = kSubCafeWait9;
        break;
    case kSubCafeWait9: {
        const u8 slot = h.find_free_spawned(h.user);
        if (slot != kSlotNone && ops.spawn_cam_spec) {
            ops.spawn_cam_spec(h.user, slot, {kMarinerCam2AngleX, 0, kAngle45, kMarinerCam2Layer});
            h.cursor->sub_step = kSubCafeBranch;
        }
        break;
    }
    case kSubCafeBranch:
        if (!ops.camera_moving || ops.camera_moving(h.user) == 0u) {
            h.vars->bytes[0] = 1u;
            h.cursor->sub_step = kSubMarinerFinish;
        }
        break;
    case kSubMarinerFinish:
        if (h.vars->bytes[0] == kVarMarinerDone) FinishScriptAndReset(h, true);
        break;
    default:
        break;
    }
}

} // namespace

TreeDropOutcome RollTreeDrop(u32 roll_index) noexcept {
    const u8 mode = kTreeDropModes[roll_index & kTreeDropMask];
    if (mode == kTreeDropSting) return TreeDropOutcome::CaterpillarSting;
    if (mode == kTreeDropSeed) return TreeDropOutcome::ShalySeed;
    return TreeDropOutcome::Empty;
}

bool CheckShisuBeachArrive(u16 area_id, i32 tile_y) noexcept {
    return area_id == kAreaSteelBeachMap && tile_y <= kBeachArriveMaxY;
}

u8 EvaluateBeachArriveSubStep(u8 facing, u64 flags) noexcept {
    if (HasFlag(flags, kFlagBeachArrived)) return kBeachArrivedSub;
    if (facing == kFacingDownLeft || facing == kFacingLeft || facing == kFacingUpLeft) return 0u;
    return kBeachEastSub;
}

void StepGisshanCampBattle(Host& host, const gisshan_camp::GisshanOps& ops) noexcept {
    gisshan_camp::StepGisshanBattle(host, ops);
}

void StepUrkanCampScene(Host& host) noexcept {
    gisshan_camp::StepUrkanCamp(host);
}

void StepShisuChapter(Host& host, const ShisuChapterOps& ops) noexcept {
    switch (static_cast<ShisuStep>(host.cursor->step)) {
    case ShisuStep::BoatVoyage:
        shisu_voyage::StepBoatVoyage(host, ops.boat);
        break;
    case ShisuStep::BoatArrival:
        shisu_voyage::StepBoatArrival(host);
        break;
    case ShisuStep::ShisuIngredients:
        shisu_voyage::StepShisuIngredients(host, ops.shisu);
        break;
    case ShisuStep::IngredientHunt:
        StepIngredientHunt(host, ops);
        break;
    case ShisuStep::Cafe:
        StepCafe(host, ops);
        break;
    case ShisuStep::ParchShisu:
        parch_shisu::StepParchShisu(host, ops.parch);
        break;
    case ShisuStep::MarinerVoyage:
        StepMarinerVoyage(host, ops);
        break;
    case ShisuStep::VoyageEnd:
        host.clear_script(host.user);
        ReturnToStart(host);
        break;
    case ShisuStep::Idle:
    default:
        break;
    }
}

} // namespace bof3::story::early_adult
