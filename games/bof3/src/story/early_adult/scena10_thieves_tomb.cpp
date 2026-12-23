#include "scena10_thieves_tomb.hpp"

namespace bof3::story::early_adult {
namespace {

using namespace domain::scenario;

[[nodiscard]] bool HasFlag(u64 flags, u32 bit) noexcept {
    return ((flags >> (bit & 63u)) & 1u) != 0u;
}

[[nodiscard]] bool TimerExpired(Cursor& cursor) noexcept {
    const u16 prev = cursor.timer;
    cursor.timer = static_cast<u16>(prev - 1u);
    return prev == 0u;
}

[[nodiscard]] bool StockMeetsThreshold(const ThievesTombOps& ops, void* user) noexcept {
    if (!ops.part_count) return false;
    ShipPartsStock stock{};
    for (usize i = 0u; i < kShipPartSlotCount; ++i) {
        stock.counts[i] = ops.part_count(user, i);
    }
    return stock.HasEnoughParts();
}

void StepShipPartsShop(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 20u:
        h.set_ui_mode(h.user, kUiFadeOut);
        h.cursor->sub_step = 21u;
        break;
    case 21u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.run_scenario(h.user, 0);
            h.set_game_request(h.user, kGameModeShop);
            h.cursor->sub_step = 22u;
        }
        break;
    case 22u:
        if (h.game_request(h.user) == kRequestIdle) {
            h.area_change(h.user, static_cast<i32>(kAreaUrkanTapaWorldMap), 0x280000, 0x220000, kFacingUp);
            h.set_request_type(h.user, kSlotNone);
            h.set_entry_mode(h.user, kSlotNone);
            h.cursor->sub_step = 23u;
        }
        break;
    case 23u:
        if (h.game_request(h.user) == kRequestIdle) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.cursor->sub_step = 24u;
        }
        break;
    case 24u:
        if (h.window_busy(h.user) == 0u) {
            h.set_flag(h.user, kFlagPartsShopDone);
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepShipPartsDeparture(Host& h) noexcept {
    if (h.cursor->sub_step == 30u) {
        if (h.test_flag(h.user, kFlagPartsReady) == 0u) {
            h.setup_party(h.user, 7);
            h.clear_script(h.user);
            ReturnToStart(h);
        } else {
            h.setup_party(h.user, 8);
            h.cursor->sub_step = 31u;
        }
    } else if (h.cursor->sub_step == 31u && h.vars->bytes[0] == 14u) {
        h.set_flag(h.user, kFlagPartsDeparture);
        h.area_change(h.user, static_cast<i32>(kAreaSteelBeach), 0x380000, 0x2C8000, kFacingLeft);
        h.vars->bytes[0] = 0u;
        h.clear_script(h.user);
        ReturnToStart(h);
    }
}

void StepShipPartsCheck(Host& h, const ThievesTombOps& ops) noexcept {
    const u8 slot = ops.active_cam_slot ? ops.active_cam_slot(h.user) : kSlotNone;
    const u8 flags = (ops.spawned_flags && slot != kSlotNone) ? ops.spawned_flags(h.user, slot) : 0u;
    if ((flags & kActorInUse) != 0u) return;
    if (StockMeetsThreshold(ops, h.user)) {
        if (ops.clear_part_stock) ops.clear_part_stock(h.user);
        h.setup_party(h.user, 4);
        h.set_flag(h.user, kFlagPartsHandedIn);
        h.cursor->sub_step = 6u;
    } else {
        h.vars->bytes[0] = 20u;
        h.cursor->sub_step = 5u;
    }
}

void StepShipParts(Host& h, const ThievesTombOps& ops) noexcept {
    if (h.cursor->sub_step >= 30u) {
        StepShipPartsDeparture(h);
        return;
    }
    if (h.cursor->sub_step >= 20u) {
        StepShipPartsShop(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 3u:
        if (h.game_request(h.user) != kRequestMessage) {
            const u8 slot = h.find_free_spawned(h.user);
            if (ops.set_active_cam_slot) ops.set_active_cam_slot(h.user, slot);
            if (slot != kSlotNone && ops.spawn_typed_actor) ops.spawn_typed_actor(h.user, slot, 0x5Eu, 0u, 0u);
            h.cursor->sub_step = 4u;
        }
        break;
    case 4u:
        StepShipPartsCheck(h, ops);
        break;
    case 6u:
        if (h.vars->bytes[0] == 0u) {
            h.cursor->step = static_cast<i8>(ThievesTombChapterStep::SeaVoyage);
            h.cursor->sub_step = 0u;
        }
        break;
    case 10u:
        h.setup_party(h.user, 3);
        h.set_flag(h.user, kFlagDockDone);
        h.clear_script(h.user);
        ReturnToStart(h);
        break;
    default:
        break;
    }
}

void StepAnglerLate(Host& h, const ThievesTombOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 5u:
        if (h.vars->bytes[0] == 0x23u) {
            WaitMessage(h, ops.angler_message ? ops.angler_message(h.user) : 0u, 6u);
        }
        break;
    case 6u:
        if (h.vars->bytes[0] == 0x24u) {
            h.play_se(h.user, AreaSe(7u));
            h.battle_scripted(h.user, static_cast<i32>(kBattleAngler));
            h.cursor->sub_step = 7u;
        }
        break;
    case 8u:
        h.set_flag(h.user, kFlagAnglerDone);
        h.area_change(h.user, static_cast<i32>(kAreaSteelBeach), 0x198000, 0x188000, kAreaEntryLoad | kFacingDownLeft);
        h.vars->bytes[0] = 0x28u;
        h.cursor->sub_step = 9u;
        break;
    case 9u:
        if (h.window_busy(h.user) == 0u) h.cursor->sub_step = 10u;
        break;
    case 10u:
        if (h.vars->bytes[0] == 0u) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void AdjustCameraZ(Host& h, const ThievesTombOps& ops, i32 delta, i32 bound, bool dive) noexcept {
    const i32 cur = ops.camera_offset_z ? ops.camera_offset_z(h.user) : (dive ? 0 : -delta);
    const i32 next = cur + delta;
    if (ops.set_camera_offset_z) ops.set_camera_offset_z(h.user, next);
    if (dive && next <= bound) {
        h.seq_stop(h.user, 0, 0);
        if (ops.set_area_draw_mode) ops.set_area_draw_mode(h.user, 1u);
        h.cursor->sub_step = 2u;
    } else if (!dive && next >= bound) {
        h.cursor->sub_step = 5u;
    }
}

void StepAnglerFight(Host& h, const ThievesTombOps& ops) noexcept {
    if (h.cursor->sub_step >= 5u) {
        StepAnglerLate(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.vars->bytes[0] == 0x1Fu) {
            h.bgm_fade_out(h.user, h.bgm_id(h.user), static_cast<i32>(kBgmCueLevel), 0x20);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        AdjustCameraZ(h, ops, -5, -0x280, true);
        break;
    case 2u:
        if (h.vars->bytes[0] == 0x20u) {
            h.battle_encounter(h.user, 0x220000, 0x1A8000, 0x24);
            h.cursor->sub_step = 3u;
        }
        break;
    case 3u:
        if (h.vars->bytes[0] == 0x21u) h.cursor->sub_step = 4u;
        break;
    case 4u:
        AdjustCameraZ(h, ops, 10, 0, false);
        break;
    default:
        break;
    }
}

void StepTidalCavesLate(Host& h, const ThievesTombOps& ops) noexcept {
    if (h.cursor->sub_step == 3u) {
        if (!ops.camera_moving || ops.camera_moving(h.user) == 0u) {
            if (ops.set_area_scene_mode) ops.set_area_scene_mode(h.user, 2u);
            h.cursor->timer = 30u;
            h.cursor->sub_step = 4u;
        }
    } else if (h.cursor->sub_step == 4u && TimerExpired(*h.cursor)) {
        h.clear_script(h.user);
        ReturnToStart(h);
    }
}

void StepTidalCaves(Host& h, const ThievesTombOps& ops) noexcept {
    if (h.cursor->sub_step >= 3u) {
        StepTidalCavesLate(h, ops);
        return;
    }
    if (h.cursor->sub_step == 0u) {
        WaitMessage(h, kMsgTidalCavesIntro, 1u);
    } else if (h.cursor->sub_step == 1u) {
        if (h.game_request(h.user) != kRequestMessage && (!ops.pad_held || ops.pad_held(h.user) != 0u)) {
            h.setup_party(h.user, 0);
            h.cursor->timer = 30u;
            if (ops.set_camera_shaking) ops.set_camera_shaking(h.user, 1u);
            h.cursor->sub_step = 2u;
        }
    } else if (h.cursor->sub_step == 2u && TimerExpired(*h.cursor)) {
        if (ops.clear_event_flag) ops.clear_event_flag(h.user, 0x4Fu);
        if (ops.set_area_scene_mode) ops.set_area_scene_mode(h.user, 1u);
        if (ops.set_camera_shaking) ops.set_camera_shaking(h.user, 0u);
        h.cursor->sub_step = 3u;
    }
}

void StepGaistMid(Host& h, const ThievesTombOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 15u:
        h.vars->bytes[0] = 10u;
        h.setup_party(h.user, 5);
        h.cursor->sub_step = 16u;
        break;
    case 16u:
        if (h.vars->bytes[0] == 0x0Eu) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone && ops.spawn_typed_actor) ops.spawn_typed_actor(h.user, slot, 0x43u, 0u, 0u);
            h.cursor->timer = 180u;
            h.cursor->sub_step = 17u;
        }
        break;
    case 17u:
        if (TimerExpired(*h.cursor)) {
            h.cursor->timer = 1u;
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = 18u;
        }
        break;
    case 18u:
        if (TimerExpired(*h.cursor)) {
            if (ops.set_area_draw_mode) ops.set_area_draw_mode(h.user, 1u);
            h.vars->bytes[0] = static_cast<u8>(h.vars->bytes[0] + 1u);
            h.cursor->sub_step = 19u;
        }
        break;
    case 19u:
        if (h.vars->bytes[0] == 0x13u) {
            const i32 px = ops.lead_pos_x ? ops.lead_pos_x(h.user) : 0;
            const i32 py = ops.lead_pos_y ? ops.lead_pos_y(h.user) : 0;
            h.battle_encounter(h.user, px, py, 0x23);
            h.battle_scripted(h.user, static_cast<i32>(kBattleGaist));
            h.cursor->sub_step = 20u;
        }
        break;
    default:
        break;
    }
}

void StepGaistOutro(Host& h, const ThievesTombOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 21u:
        h.set_flag(h.user, kFlagGaistWon);
        h.area_change(h.user, static_cast<i32>(kAreaCliffGaist), TileHalfCoord(63), TileHalfCoord(233), kFacingLeft);
        h.set_request_type(h.user, kSlotNone);
        h.set_entry_mode(h.user, kSlotNone);
        h.set_prev_selection(h.user, 0x49u);
        h.vars->bytes[0] = 0u;
        h.cursor->sub_step = 22u;
        break;
    case 22u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, kAreaDrawAll);
            h.set_ui_mode(h.user, kUiFadeIn);
            h.cursor->sub_step = 23u;
        }
        break;
    case 23u:
        if (h.window_busy(h.user) == 0u) h.cursor->sub_step = 24u;
        break;
    case 24u:
        if (h.vars->bytes[0] == 0x0Cu) {
            const u8 slot = h.find_free_spawned(h.user);
            if (slot != kSlotNone && ops.spawn_typed_actor) ops.spawn_typed_actor(h.user, slot, 0x6Bu, 0u, 0u);
            h.cursor->sub_step = 25u;
        }
        break;
    case 25u:
        if (h.vars->bytes[0] == 0u) {
            h.set_flag(h.user, kFlagGaistComplete);
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepGaistDuel(Host& h, const ThievesTombOps& ops) noexcept {
    if (h.cursor->sub_step >= 21u) {
        StepGaistOutro(h, ops);
        return;
    }
    if (h.cursor->sub_step >= 15u) {
        StepGaistMid(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 5u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_flag(h.user, kFlagGaistPromptDone);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~0x10u)));
            h.setup_party(h.user, 3);
            h.vars->bytes[0] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case 8u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_script(h.user);
            h.set_flag(h.user, kFlagGaistAccepted);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) & static_cast<u16>(~0x10u)));
            h.scenario_dispatch(h.user, 3);
            h.setup_party(h.user, 4);
            ReturnToStart(h);
        }
        break;
    case 10u:
        WaitMessage(h, kMsgGaistPrompt, 11u);
        break;
    case 11u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

} // namespace

bool ShipPartsStock::HasEnoughParts() const noexcept {
    for (usize i = 0u; i < kShipPartSlotCount; ++i) {
        if (counts[i] < kRequiredShipParts[i]) return false;
    }
    return true;
}

u8 ShipPartsStock::FirstPartCount() const noexcept {
    for (u8 count : counts) {
        if (count != 0u) return count;
    }
    return 0u;
}

void ShipPartsStock::ConsumeAll() noexcept {
    counts = {};
}

GarrGateResult EvaluateGarrGate(bool has_garr, u64 flags) noexcept {
    if (!has_garr) {
        return {true, false, ThievesTombChapterStep::Idle, 0u, 0u, 0x10u};
    }
    if (!HasFlag(flags, kFlagGaistComplete) && !HasFlag(flags, 0x33u)) {
        return {true, true, ThievesTombChapterStep::TowerEntry, 0x23u, 0x33u, 0u};
    }
    return {};
}

void StepThievesTombChapter(Host& host, const ThievesTombOps& ops) noexcept {
    switch (static_cast<ThievesTombChapterStep>(host.cursor->step)) {
    case ThievesTombChapterStep::ShipParts:
        StepShipParts(host, ops);
        break;
    case ThievesTombChapterStep::AnglerFight:
        StepAnglerFight(host, ops);
        break;
    case ThievesTombChapterStep::TidalCaves:
        StepTidalCaves(host, ops);
        break;
    case ThievesTombChapterStep::GaistDuel:
        StepGaistDuel(host, ops);
        break;
    case ThievesTombChapterStep::GarrFlashback:
    case ThievesTombChapterStep::DeisMeeting:
    case ThievesTombChapterStep::GuildDock:
    case ThievesTombChapterStep::SeaVoyage:
    case ThievesTombChapterStep::ZigVoyage:
    case ThievesTombChapterStep::CaveTrigger:
    case ThievesTombChapterStep::TowerEntry:
        host.clear_script(host.user);
        ReturnToStart(host);
        break;
    case ThievesTombChapterStep::Idle:
    default:
        break;
    }
}

} // namespace bof3::story::early_adult
