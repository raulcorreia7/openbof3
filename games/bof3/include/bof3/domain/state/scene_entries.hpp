#pragma once

#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/domain/state/scene_events.hpp>
#include <bof3/types.hpp>

namespace bof3::domain::state {

inline constexpr usize kGameMember0PosXOffset = 0x34u;
inline constexpr usize kGameMember0PosYOffset = 0x38u;

// Offset used by Scene_RunMineEntry (0x16u) in retail state_mode_ops.hpp.
inline constexpr usize kMineEventTimerOffset = 0x16u;

inline constexpr usize kSaveReturnPointXOffset = 0x768u;
inline constexpr usize kSaveReturnPointYOffset = 0x76Cu;
inline constexpr usize kSaveReturnPointAreaIdOffset = 0x770u;

inline constexpr u16 kAreaWalkEntryPending = 0x0040u;
inline constexpr i32 kAreaDaunaMineZombieDragon = 0x6C;
inline constexpr i32 kAreaDaunaMineBais = 0x22;
inline constexpr i32 kAreaDaunaMineIntro = 0x04;
inline constexpr i32 kAreaEntryMapLoading = 0x80;
inline constexpr i32 kFacingUp = 1;
inline constexpr i32 kFacingDown = 5;
inline constexpr i32 kFacingDownRight = 4;
inline constexpr i32 kItemCategoryItem = 0;
inline constexpr i32 kItemFaerieTiara = 0x57;

using SetupPartyFn = void (*)(u8);
using RequestAreaChangeFn = void (*)(i32, i32, i32, i32);
using FlagFn = void (*)(u8*, i32);
using TestFlagFn = i32 (*)(const u8*, i32);
using ItemCountFn = i32 (*)(i32, i32, i32);
using StartMessageFn = void (*)(i32);

struct MineEntryContext {
    u8* save_data;
    u8* script_vars;
    const u8* game_request;
    const u8* step_args;
    VoidFn set_script_active;
    VoidFn clear_script_active;
    SetupPartyFn setup_party;
    RequestAreaChangeFn request_area_change;
    FlagFn clear_flag;
};

inline void request_mine_destination(u8 selection, RequestAreaChangeFn request_area_change) {
    switch (selection) {
    case 0u:
    case 4u:
        request_area_change(kAreaDaunaMineZombieDragon, 17 << 16, 89 << 16, kAreaEntryMapLoading | kFacingDown);
        return;
    case 1u:
    case 2u:
        request_area_change(kAreaDaunaMineBais, 52 << 16, 67 << 16, kAreaEntryMapLoading | kFacingUp);
        return;
    case 3u:
    case 5u:
        request_area_change(kAreaDaunaMineIntro, 62 << 16, 5 << 16, kAreaEntryMapLoading | kFacingUp);
        return;
    default:
        return;
    }
}

inline void mine_entry_tick_timer(const MineEntryContext& ctx, u8 sel) {
    const u16 timer = static_cast<u16>(read_at<u16>(ctx.save_data, kMineEventTimerOffset) - 1u);
    write_at<u16>(ctx.save_data, kMineEventTimerOffset, timer);
    if (timer == 0u) {
        request_mine_destination(sel, ctx.request_area_change);
        write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 4);
    }
}

inline void mine_entry_finish(const MineEntryContext& ctx) {
    if (ctx.script_vars[3] != 0x31u) {
        return;
    }
    ctx.script_vars[3] = 0u;
    ctx.clear_script_active();
    u8* event_flags = ctx.save_data + kSaveSceneEventFlagsOffset;
    ctx.clear_flag(event_flags, 30);
    ctx.clear_flag(event_flags, 31);
    write_at<u8>(ctx.save_data, kSaveSceneEventModeOffset, kSceneEventNone);
    write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 0);
    write_at<u8>(ctx.save_data, kSaveSceneEventSelectionOffset, 0u);
}

inline void scene_run_mine_entry(const MineEntryContext& ctx) {
    const i8 step = read_at<i8>(ctx.save_data, kSaveSceneEventStepOffset);
    const u8 sel = read_at<u8>(ctx.save_data, kSaveSceneEventSelectionOffset);
    switch (step) {
    case 0:
        if (*ctx.game_request != kGameRequestMessage) {
            ctx.set_script_active();
            write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 1);
        }
        return;
    case 1:
        ctx.setup_party(ctx.step_args[sel]);
        write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 2);
        return;
    case 2:
        if (ctx.script_vars[3] == 0x20u) {
            write_at<u16>(ctx.save_data, kMineEventTimerOffset, 16u);
            write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 3);
        }
        return;
    case 3:
        mine_entry_tick_timer(ctx, sel);
        return;
    case 4:
        mine_entry_finish(ctx);
        return;
    default:
        return;
    }
}

struct FairyEntryContext {
    u8* save_data;
    const u8* game_state;
    const u8* game_area;
    u8* game_request;
    u16* area_walk_flags;
    VoidFn set_script_active;
    VoidFn clear_script_active;
    ItemCountFn item_count;
    StartMessageFn start_message;
    TestFlagFn test_flag;
    RequestAreaChangeFn request_area_change;
};

inline void fairy_entry_warp(const FairyEntryContext& ctx) {
    const u8* event_flags = ctx.save_data + kSaveSceneEventFlagsOffset;
    i32 seed = 0xB9;
    for (i32 bit = 0xFF; bit >= 246; --bit, --seed) {
        if (ctx.test_flag(event_flags, bit) != 0) break;
    }
    write_at<i32>(ctx.save_data, kSaveReturnPointXOffset, read_at<i32>(ctx.game_state, kGameMember0PosXOffset));
    write_at<i32>(ctx.save_data, kSaveReturnPointYOffset, read_at<i32>(ctx.game_state, kGameMember0PosYOffset));
    write_at<u16>(ctx.save_data, kSaveReturnPointAreaIdOffset, read_at<u16>(ctx.game_area, 0u));
    ctx.request_area_change(seed & 0xFFFF, 67 << 16, 22 << 16, kFacingDownRight);
    *ctx.area_walk_flags = static_cast<u16>(*ctx.area_walk_flags | kAreaWalkEntryPending);
    ctx.clear_script_active();
    write_at<u8>(ctx.save_data, kSaveSceneEventModeOffset, kSceneEventNone);
    write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 0);
}

inline void world_map_run_fairy_entry(const FairyEntryContext& ctx) {
    const i8 step = read_at<i8>(ctx.save_data, kSaveSceneEventStepOffset);
    switch (step) {
    case 0: {
        ctx.set_script_active();
        const i32 has_tiara = ctx.item_count(kItemCategoryItem, kItemFaerieTiara, 0) & 0xFFFF;
        ctx.start_message(has_tiara != 0 ? 0x21 : 0x20);
        *ctx.game_request = kGameRequestMessage;
        write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, static_cast<i8>(step + 1));
        return;
    }
    case 1:
        if (*ctx.game_request != kGameRequestMessage) {
            ctx.clear_script_active();
            write_at<u8>(ctx.save_data, kSaveSceneEventModeOffset, kSceneEventNone);
            write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 0);
        }
        return;
    case 2:
        if (*ctx.game_request != static_cast<u8>(step)) {
            fairy_entry_warp(ctx);
        }
        return;
    default:
        return;
    }
}

} // namespace bof3::domain::state
