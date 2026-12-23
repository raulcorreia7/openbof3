#include "scena12_sea_of_trees.hpp"

#include <array>

namespace bof3::story::early_adult {
namespace {

using namespace domain::scenario;

inline constexpr u16 kMarinerHutArea = 101u;

[[nodiscard]] bool HasFlag(u64 flags, u32 bit) noexcept {
    return ((flags >> (bit & 63u)) & 1u) != 0u;
}

void SpawnActorIfFree(Host& h, const BlackShipOps& ops, u8 actor_type, u8 mode) noexcept {
    if (!ops.spawn_typed_actor) return;
    const u8 slot = h.find_free_spawned(h.user);
    if (slot != kSlotNone) ops.spawn_typed_actor(h.user, slot, actor_type, mode);
}

void SpawnCamToVar3(Host& h, const BlackShipOps& ops, const SpawnCameraSpec& spec) noexcept {
    const u8 slot = h.find_free_spawned(h.user);
    if (slot != kSlotNone && ops.spawn_cam_spec) {
        ops.spawn_cam_spec(h.user, slot, spec);
        if (ops.set_script_var3_slot) ops.set_script_var3_slot(h.user, slot);
    }
}

void MarkExclusiveCharFlag(Host& h) noexcept {
    const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
    u32 keep = 0u;
    if (idx >= 7u && idx <= 10u) {
        keep = 0x1Au + static_cast<u32>(idx - 7u);
    } else if (idx >= 13u && idx <= 18u) {
        keep = 0x1Eu + static_cast<u32>(idx - 13u);
    } else {
        return;
    }
    for (u32 bit = 0x1Au; bit <= 0x23u; ++bit) {
        if (bit == keep)
            h.set_flag(h.user, bit);
        else
            h.clear_flag(h.user, bit);
    }
}

void StepShipBoardingLate(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 21u:
        if (h.vars->bytes[0] == 6u) {
            h.vars->bytes[2] = 2u;
            h.vars->bytes[0] = 0u;
            h.set_flag(h.user, kFlagMarinerHut);
            h.area_change(h.user, static_cast<i32>(kMarinerHutArea), TileCoord(68), TileHalfCoord(17),
                          kAreaEntryLoad | kFacingUpRight);
            h.set_prev_selection(h.user, kSlotNone);
            h.cursor->sub_step = 22u;
        }
        break;
    case 22u:
        if (h.window_busy(h.user) == 0u) WaitMessage(h, kMsgMarinerFlashback, 23u);
        break;
    case 25u:
        if (h.vars->bytes[0] == 4u) {
            h.set_ui_mode(h.user, kUiSlowFadeOut);
            h.cursor->sub_step = 26u;
        }
        break;
    case 26u:
        if (h.window_busy(h.user) == 0u) {
            h.vars->bytes[0] = 0u;
            h.set_area_draw_flags(h.user, 0u);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ 0x16u));
            WaitMessage(h, kMsgMarinerFlashback, 27u);
        }
        break;
    case 27u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_game_request(h.user, kGameModeShop);
            h.cursor->sub_step = 28u;
        }
        break;
    case 28u:
        if (h.game_request(h.user) == kRequestIdle) {
            h.set_flag(h.user, kFlagShopDone);
            h.rebuild_party(h.user);
            MarkExclusiveCharFlag(h);
            h.area_change(h.user, static_cast<i32>(kAreaBoatAfterBlackShip), TileCoord(61), TileHalfCoord(87),
                          kAreaEntryLoad | kFacingRight);
            h.cursor->sub_step = 29u;
        }
        break;
    default:
        break;
    }
}

void StepShipBoardingDone(Host& h) noexcept {
    if (h.game_request(h.user) != kRequestMessage) {
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        FinishScriptAndReset(h, true);
    }
}

void StepShipBoarding(Host& h) noexcept {
    if (h.cursor->sub_step == 11u || h.cursor->sub_step == 29u || h.cursor->sub_step == 39u) {
        StepShipBoardingDone(h);
        return;
    }
    if (h.cursor->sub_step >= 21u) {
        StepShipBoardingLate(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        h.vars->bytes[0] = 0u;
        h.vars->bytes[2] = 0u;
        h.area_change(h.user, static_cast<i32>(kAreaBoatAfterBlackShip), TileCoord(5), TileCoord(93), kAreaEntryLoad);
        h.cursor->sub_step = 1u;
        break;
    case 1u:
        h.start_scroll(h.user, 0);
        h.cursor->sub_step = 2u;
        break;
    case 2u:
        if (h.vars->bytes[0] == 5u && h.window_busy(h.user) == 0u) {
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | 0x16u));
            h.set_flag(h.user, kFlagShipEntered);
            h.set_flag(h.user, kFlagShipBoarded);
            FinishScriptAndReset(h, true);
        }
        break;
    case 10u:
        WaitMessage(h, kMsgBoardingIntro, 11u);
        break;
    case 20u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.vars->bytes[0] = 1u;
            h.setup_party(h.user, 1);
            h.cursor->sub_step = 21u;
        }
        break;
    default:
        break;
    }
}

void StepShipBoardingPalette(Host& h, const BlackShipOps& ops) noexcept {
    if (h.cursor->sub_step == 23u && h.game_request(h.user) != kRequestMessage) {
        if (ops.apply_greyscale_palette) ops.apply_greyscale_palette(h.user);
        h.set_area_draw_flags(h.user, kAreaDrawAll);
        h.vars->bytes[0] = 1u;
        h.vars->bytes[2] = 0u;
        h.cursor->sub_step = 24u;
    } else if (h.cursor->sub_step == 24u && h.vars->bytes[0] == 2u) {
        h.vars->bytes[2] = 0u;
        h.vars->bytes[0] = 0u;
        h.set_flag(h.user, kFlagBoatAfterShip);
        h.area_change(h.user, static_cast<i32>(kAreaBoatAfterBlackShip), TileCoord(30), TileCoord(93),
                      kAreaEntryLoad | kFacingUpRight);
        h.bgm_play(h.user, 0x8F, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
        h.cursor->sub_step = 25u;
    }
}

void StepBoostGameLate(Host& h, const BlackShipOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 20u: {
        if (h.game_request(h.user) == kRequestMessage) break;
        h.vars->bytes[0] = 1u;
        const u8 count = ops.boost_counter ? ops.boost_counter(h.user) : 0u;
        if (EvaluateBoostCounter(count)) {
            h.setup_party(h.user, 9);
            h.set_flag(h.user, kFlagShipEntered);
            h.cursor->sub_step = 40u;
        } else {
            h.setup_party(h.user, 6);
            h.cursor->sub_step = 21u;
        }
        break;
    }
    case 21u:
        if (h.vars->bytes[0] == 0x23u) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[1] = 1u;
            h.area_change(h.user, static_cast<i32>(kAreaBlackShipBoostCounter), TileCoord(12), TileCoord(89),
                          kAreaEntryLoad | kFacingLeft);
            h.cursor->sub_step = 22u;
        }
        break;
    case 22u:
        if (h.vars->bytes[0] == 10u) {
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 10u;
            h.vars->bytes[3] = 0u;
            if (ops.set_event_flag) ops.set_event_flag(h.user, 0x29u);
            h.clear_flag(h.user, kFlagBoostIntroDone);
            h.clear_script(h.user);
            ReturnToStart(h);
            SpawnActorIfFree(h, ops, 0x77u, 0u);
        }
        break;
    case 27u:
        WaitMessage(h, kMsgBoostWarning, 28u);
        break;
    case 28u:
        if (h.game_request(h.user) != kRequestMessage) FinishScriptAndReset(h, true);
        break;
    case 40u:
        if (h.vars->bytes[0] == 0x14u) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 3u;
            h.set_flag(h.user, kFlagBoostWon);
            h.area_change(h.user, static_cast<i32>(kAreaBoatAfterBlackShip), TileCoord(6), TileCoord(92),
                          kAreaEntryLoad | kFacingDown);
            h.cursor->sub_step = 41u;
        }
        break;
    default:
        break;
    }
}

void StepBoostGameStart(Host& h, const BlackShipOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 5u:
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | 0x20u));
        h.setup_party(h.user, 3);
        h.cursor->sub_step = 6u;
        break;
    case 6u:
        if (h.vars->bytes[0] == 4u) {
            h.vars->bytes[2] = 2u;
            h.area_change(h.user, static_cast<i32>(kAreaBlackShipBoostCounter), TileCoord(4), TileCoord(1),
                          kAreaEntryLoad | kFacingDownRight);
            h.cursor->sub_step = 7u;
        }
        break;
    case 7u:
        h.start_scroll(h.user, 0);
        h.cursor->sub_step = 8u;
        break;
    case 8u:
        if (h.vars->bytes[0] == 10u) {
            h.vars->bytes[0] = 0u;
            h.vars->bytes[2] = 1u;
            h.set_flag(h.user, kFlagBoostStarted);
            h.area_change(h.user, static_cast<i32>(kAreaBlackShipBoostCounter), TileCoord(12), TileCoord(89),
                          kAreaEntryLoad | kFacingDown);
            h.cursor->sub_step = 9u;
        }
        break;
    case 9u:
        if (h.vars->bytes[0] == 10u) {
            h.set_flag(h.user, kFlagBoostReady);
            h.vars->bytes[1] = 0u;
            h.vars->bytes[2] = 10u;
            h.vars->bytes[3] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
            SpawnActorIfFree(h, ops, 0x77u, 0u);
        }
        break;
    default:
        break;
    }
}

void StepBoostGame(Host& h, const BlackShipOps& ops) noexcept {
    if (h.cursor->sub_step >= 20u) {
        StepBoostGameLate(h, ops);
        return;
    }
    if (h.cursor->sub_step >= 5u) {
        StepBoostGameStart(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        WaitMessage(h, kMsgBoostIntro, 1u);
        break;
    case 1u:
        if (h.game_request(h.user) != kRequestMessage) FinishScriptAndReset(h, true);
        break;
    case 2u:
        if (h.game_request(h.user) != kRequestMessage) {
            SpawnActorIfFree(h, ops, 0x77u, 2u);
            WaitMessage(h, kMsgBoostCounter, 3u);
        }
        break;
    case 3u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.set_flag(h.user, kFlagBoostIntroDone);
            h.vars->bytes = {10u, 0u, 10u, 0u};
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

void StepAmmoniteRemarks(Host& h, const BlackShipOps& ops) noexcept {
    if (h.vars->bytes[0] != 9u) return;
    std::array<u8, 8> order{};
    std::array<u32, 8> msgs{};
    const usize n = ops.party_order ? ops.party_order(h.user, order) : 0u;
    const usize msg_count = CollectAmmonitePartyMessages(std::span<const u8>{order.data(), n}, msgs);
    for (usize i = 0u; i < msg_count; ++i) h.start_message(h.user, msgs[i]);
    h.set_game_request(h.user, kRequestMessage);
    h.cursor->sub_step = 15u;
}

void StepAmmoniteMid(Host& h, const BlackShipOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 12u:
        if (h.vars->bytes[0] == 6u) {
            h.setup_party(h.user, 2);
            SpawnCamToVar3(h, ops, {-0x2AA, 0, kAngle45, 0x28u});
            h.cursor->sub_step = 13u;
        }
        break;
    case 13u: {
        const u8 slot = ops.script_var3_slot ? ops.script_var3_slot(h.user) : kSlotNone;
        const u8 flags = (ops.spawned_flags && slot != kSlotNone) ? ops.spawned_flags(h.user, slot) : 0u;
        if (flags == 0u && (!ops.camera_moving || ops.camera_moving(h.user) == 0u)) {
            h.vars->bytes[0] = 7u;
            h.cursor->sub_step = 14u;
        }
        break;
    }
    case 14u:
        StepAmmoniteRemarks(h, ops);
        break;
    case 15u:
        if (h.game_request(h.user) == kRequestIdle) {
            h.vars->bytes[0] = 0x0Au;
            h.cursor->sub_step = 16u;
        }
        break;
    case 16u:
        h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) | kFlagScrollLock));
        h.cursor->sub_step = 17u;
        break;
    default:
        break;
    }
}

void StepAmmoniteEarly(Host& h, const BlackShipOps& ops) noexcept {
    if (h.cursor->sub_step >= 12u) {
        StepAmmoniteMid(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 0u:
        if (!ops.member2_field_mode || ops.member2_field_mode(h.user) != 3u) {
            h.setup_party(h.user, 0);
            h.cursor->sub_step = 1u;
        }
        break;
    case 1u:
        if (h.vars->bytes[0] == 1u) {
            h.set_flag(h.user, kFlagAmmonitePreDone);
            h.vars->bytes[0] = 0u;
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    case 2u:
        h.vars->bytes[0] = 0u;
        FinishScriptAndReset(h, false);
        break;
    case 10u:
        h.seq_stop(h.user, 0, 0);
        h.bgm_play(h.user, 0xA4, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
        h.setup_party(h.user, 1);
        h.start_scroll(h.user, 0);
        h.cursor->sub_step = 11u;
        break;
    case 11u:
        if (h.vars->bytes[0] == 2u) {
            SpawnCamToVar3(h, ops, {-0x32E, 0, 0x8A, 0x28u});
            h.cursor->sub_step = 12u;
        }
        break;
    default:
        break;
    }
}

void StepAmmoniteOutro(Host& h, const BlackShipOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 30u:
        if (!ops.camera_moving || ops.camera_moving(h.user) == 0u) {
            h.setup_party(h.user, 3);
            h.cursor->sub_step = 31u;
        }
        break;
    case 31u:
        if (h.vars->bytes[0] == 1u) {
            const i32 m2x = ops.member2_pos_x ? ops.member2_pos_x(h.user) : 0;
            h.battle_encounter(h.user, m2x + 0x30000, 0x258000, 0x26);
            h.battle_scripted(h.user, static_cast<i32>(kBattleAmmonite));
            h.cursor->sub_step = 32u;
        }
        break;
    case 32u:
        if (h.vars->bytes[0] == 5u) {
            h.set_flag(h.user, kFlagAmmoniteDone);
            h.set_game_flags(h.user, static_cast<u16>(h.game_flags(h.user) ^ kFlagScrollLock));
            FinishScriptAndReset(h, false);
        }
        break;
    case 33u:
        h.vars->bytes[0] = 0u;
        h.start_scroll(h.user, 2);
        h.set_flag(h.user, kFlagAmmoniteDone);
        h.cursor->sub_step = 34u;
        break;
    case 46u:
        WaitMessage(h, 0x0Bu, 47u);
        break;
    case 47u:
        if (h.game_request(h.user) == kRequestIdle) {
            h.vars->bytes[2] = 0u;
            h.cursor->sub_step = 0u;
        }
        break;
    default:
        break;
    }
}

void StepAmmoniteLate(Host& h, const BlackShipOps& ops) noexcept {
    if (h.cursor->sub_step >= 30u) {
        StepAmmoniteOutro(h, ops);
        return;
    }
    switch (h.cursor->sub_step) {
    case 20u:
        if (!ops.camera_moving || ops.camera_moving(h.user) == 0u) {
            h.setup_party(h.user, 4);
            h.start_scroll(h.user, 4);
            h.cursor->sub_step = 21u;
        }
        break;
    case 21u:
        if (h.vars->bytes[0] == 0x18u) {
            h.set_flag(h.user, kFlagAmmoniteStarted);
            h.battle_encounter(h.user, 0x348000, 0x258000, 0x26);
            h.cursor->sub_step = 22u;
        }
        break;
    case 22u:
        if (h.vars->bytes[0] == 0x19u) {
            h.battle_scripted(h.user, static_cast<i32>(kBattleAmmonite));
            h.cursor->sub_step = 23u;
        }
        break;
    default:
        break;
    }
}

} // namespace

bool EvaluateBoostCounter(u8 counter_value) noexcept {
    return counter_value >= static_cast<u8>(kBoostTarget - kBoostTolerance) &&
           counter_value <= static_cast<u8>(kBoostTarget + kBoostTolerance);
}

u8 CheckBoostConsole(u8 lead_char_id) noexcept {
    return lead_char_id == kCharMomoId ? 5u : 0u;
}

bool CanToggleShipSwitch(u64 flags) noexcept {
    return !HasFlag(flags, 42u);
}

usize CollectAmmonitePartyMessages(std::span<const u8> party_order, std::span<u32> out_msgs) noexcept {
    usize written = 0u;
    const auto push_if_present = [&](u8 char_id, u32 msg_id) {
        if (written >= out_msgs.size()) return;
        for (u8 id : party_order) {
            if (id == char_id) {
                out_msgs[written++] = msg_id;
                return;
            }
        }
    };
    push_if_present(kCharGarrId, 5u);
    push_if_present(kCharNinaAdultId, 4u);
    push_if_present(kCharMomoId, 3u);
    push_if_present(kCharReiId, 2u);
    return written;
}

void StepShipTalkOrBeach(BlackShipStep step, Host& host) noexcept {
    if (step == BlackShipStep::ShipTalk) {
        if (host.cursor->sub_step == 10u && host.game_request(host.user) != kRequestMessage) {
            host.vars->bytes[0] = 0x32u;
            host.cursor->sub_step = 11u;
        } else if (host.cursor->sub_step == 11u && host.vars->bytes[1] == 10u) {
            host.vars->bytes[1] = 0u;
            host.clear_script(host.user);
            ReturnToStart(host);
        }
        return;
    }
    if (host.cursor->sub_step == 50u)
        WaitMessage(host, kMsgBeachPromptA, 51u);
    else if (host.cursor->sub_step == 60u)
        WaitMessage(host, kMsgBeachPromptB, 51u);
    else if (host.cursor->sub_step == 51u && host.game_request(host.user) != kRequestMessage) {
        host.clear_script(host.user);
        ReturnToStart(host);
    }
}

void StepBlackShipChapter(Host& host, const BlackShipOps& ops) noexcept {
    const auto step = static_cast<BlackShipStep>(host.cursor->step);
    if (step == BlackShipStep::ShipTalk || step == BlackShipStep::BeachPrompt) {
        StepShipTalkOrBeach(step, host);
        return;
    }
    switch (step) {
    case BlackShipStep::ShipBoarding:
        if (host.cursor->sub_step == 23u || host.cursor->sub_step == 24u)
            StepShipBoardingPalette(host, ops);
        else
            StepShipBoarding(host);
        break;
    case BlackShipStep::BoostGame:
        StepBoostGame(host, ops);
        break;
    case BlackShipStep::ShipLaunch:
        host.set_flag(host.user, kFlagLaunchDone);
        host.set_flag(host.user, kFlagShipLaunched);
        FinishScriptAndReset(host, true);
        break;
    case BlackShipStep::ShipDeck:
        host.set_flag(host.user, kFlagDeckDone);
        host.set_flag(host.user, kFlagSwitchComplete);
        FinishScriptAndReset(host, true);
        break;
    case BlackShipStep::ShipCabins:
        host.set_flag(host.user, kFlagCabinsDone);
        FinishScriptAndReset(host, true);
        break;
    case BlackShipStep::Ammonite:
        if (host.cursor->sub_step <= 16u)
            StepAmmoniteEarly(host, ops);
        else
            StepAmmoniteLate(host, ops);
        break;
    default:
        break;
    }
}

} // namespace bof3::story::early_adult
