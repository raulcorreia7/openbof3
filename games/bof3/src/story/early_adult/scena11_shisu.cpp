#include "scena11_shisu.hpp"

namespace bof3::story::early_adult {
namespace {

using namespace domain::scenario;

[[nodiscard]] bool HasFlag(u64 flags, u32 bit) noexcept {
    return ((flags >> (bit & 63u)) & 1u) != 0u;
}

void StepIngredientTreeRoll(Host& h, const ShisuChapterOps& ops) noexcept {
    if (h.lead_char_id(h.user) != kCharPecoId) {
        h.cursor->sub_step = 0x32u;
        return;
    }
    if (h.find_free_spawned(h.user) == kSlotNone) return;
    const TreeDropOutcome outcome = RollTreeDrop(ops.roll_tree_drop ? ops.roll_tree_drop(h.user) : 0u);
    if (outcome == TreeDropOutcome::CaterpillarSting) h.cursor->sub_step = 1u;
    else if (outcome == TreeDropOutcome::ShalySeed) h.cursor->sub_step = 5u;
    else h.cursor->sub_step = 0x32u;
}

void StepIngredientHuntLate(Host& h, const ShisuChapterOps& ops) noexcept {
    if (h.cursor->sub_step == 0x14u) {
        if (h.lead_char_id(h.user) != kCharRyuAdult) {
            h.cursor->sub_step = 0x32u;
            return;
        }
        h.play_se(h.user, 6u);
        WaitMessage(h, kMsgHorseradishFound, 0x15u);
    } else if (h.cursor->sub_step == 0x15u && h.game_request(h.user) != kRequestMessage) {
        if (ops.add_item) ops.add_item(h.user, kItemCategoryItem, kItemHorseradish, kHorseradishRewardCount);
        h.cursor->sub_step = 0x32u;
    } else if (h.cursor->sub_step == 0x32u) {
        FinishScriptAndReset(h, true);
    }
}

void StepIngredientHunt(Host& h, const ShisuChapterOps& ops) noexcept {
    if (h.cursor->sub_step >= 0x14u) {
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
    case 6u:
        if (h.game_request(h.user) != kRequestMessage) {
            if (h.cursor->sub_step == 6u) h.play_se(h.user, 6u);
            h.cursor->sub_step = 0x32u;
        }
        break;
    case 5u: {
        const u8 added = ops.add_item
                             ? ops.add_item(h.user, kItemCategoryItem, kItemShalySeed, kShalySeedRewardCount)
                             : 1u;
        WaitMessage(h, added != 0u ? kMsgShalySeedFound : 0u, static_cast<u8>(added != 0u ? 6u : 2u));
        break;
    }
    default:
        break;
    }
}

void StepCafeLate(Host& h, const ShisuChapterOps& ops) noexcept {
    if (h.cursor->sub_step == 4u) {
        if (h.vars->bytes[0] == 3u) {
            h.setup_party(h.user, 3);
            h.cursor->sub_step = 2u;
        } else if (h.vars->bytes[0] == 0x14u) {
            h.cursor->sub_step = 5u;
        }
    } else if (h.cursor->sub_step == 5u) {
        if (h.game_request(h.user) != kRequestMessage) h.cursor->sub_step = 6u;
    } else if (h.cursor->sub_step == 6u) {
        if (ops.spawn_typed_actor) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone) ops.spawn_typed_actor(h.user, slot, 0x8Cu);
        }
        FinishScriptAndReset(h, true);
    }
}

void StepCafe(Host& h, const ShisuChapterOps& ops) noexcept {
    if (h.cursor->sub_step >= 4u) {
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
        if (h.vars->bytes[0] == 3u) {
            h.vars->bytes[0] = 0u;
            h.seq_fade_out(h.user, 0, 0, 4, 0x1E);
            h.set_flag(h.user, kFlagCafeDone);
            h.area_change(h.user, static_cast<i32>(kAreaCafe), 0x300000, 0x198000, kAreaEntryLoad | kFacingUpRight);
            h.set_prev_selection(h.user, 0x7Du);
            h.cursor->sub_step = 2u;
        }
        break;
    case 2u:
        if (h.vars->bytes[0] == 5u) h.cursor->sub_step = 3u;
        break;
    case 3u:
        if (h.vars->bytes[0] == 9u) h.cursor->sub_step = 4u;
        break;
    default:
        break;
    }
}

void StepMarinerVoyage(Host& h, const ShisuChapterOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        h.set_flag(h.user, kFlagMarinerVoyage);
        h.area_change(h.user, static_cast<i32>(kAreaLegendaryMarinerHut), 0x240000, 0x250000, kAreaEntryLoad);
        h.cursor->sub_step = 1u;
        break;
    case 1u: {
        h.start_scroll(h.user, 0);
        if (ops.set_camera_offset_z_half_delta) ops.set_camera_offset_z_half_delta(h.user, -0x500);
        const u8 slot = h.find_free_spawned(h.user);
        if (slot != kSlotNone && ops.spawn_cam_spec) {
            ops.spawn_cam_spec(h.user, slot, {-0x1A2, 0, kAngle45, 4u});
            h.cursor->sub_step = 2u;
        }
        break;
    }
    case 2u:
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.cursor->sub_step = 3u;
        break;
    case 3u: {
        const u8 slot = h.find_free_spawned(h.user);
        if (slot != kSlotNone && ops.spawn_cam_spec) {
            ops.spawn_cam_spec(h.user, slot, {-0x2AA, 0, kAngle45, 0xFFu});
            h.cursor->sub_step = 4u;
        }
        break;
    }
    case 4u:
        if (!ops.camera_moving || ops.camera_moving(h.user) == 0u) {
            h.vars->bytes[0] = 1u;
            h.cursor->sub_step = 6u;
        }
        break;
    case 6u:
        if (h.vars->bytes[0] == 4u) FinishScriptAndReset(h, true);
        break;
    default:
        break;
    }
}

} // namespace

TreeDropOutcome RollTreeDrop(u32 roll_index) noexcept {
    const u8 mode = kTreeDropModes[roll_index & 0x0Fu];
    if (mode == 2u) return TreeDropOutcome::CaterpillarSting;
    if (mode == 5u) return TreeDropOutcome::ShalySeed;
    return TreeDropOutcome::Empty;
}

bool CheckShisuBeachArrive(u16 area_id, i32 tile_y) noexcept {
    return area_id == kAreaSteelBeachMap && tile_y <= 22;
}

u8 EvaluateBeachArriveSubStep(u8 facing, u64 flags) noexcept {
    if (HasFlag(flags, kFlagBeachArrived)) return 0x3Cu;
    if (facing == kFacingDownLeft || facing == kFacingLeft || facing == kFacingUpLeft) return 0u;
    return 0x32u;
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
