#pragma once

#include <bof3/types.hpp>

#include <cstring>

namespace bof3::state_mode_ops {

// Verified LP64 offsets for Actor, PaletteFade, GameState, SaveData, Battle, AreaCamera, and SysThread.
inline constexpr usize kActorFlagsOffset = 0x00u;
inline constexpr usize kActorModeOffset = 0x01u;
inline constexpr usize kActorVars0Offset = 0x03u;
inline constexpr usize kActorVars1Offset = 0x04u;
inline constexpr usize kActorVars3Offset = 0x06u;
inline constexpr usize kActorInteractionFlagsOffset = 0x84u;
inline constexpr usize kActorFadeSlotOffset = 0xA3u;
inline constexpr usize kActorActionIndexOffset = 0xA4u;

inline constexpr usize kPaletteFadeStride = 0x10u;
inline constexpr usize kPaletteFadeOffsetROffset = 0x02u;
inline constexpr usize kPaletteFadeOffsetGOffset = 0x03u;
inline constexpr usize kPaletteFadeOffsetBOffset = 0x04u;
inline constexpr usize kPaletteFadeTargetOffset = 0x08u;
inline constexpr usize kPaletteFadeCount = 32u;
inline constexpr u8 kColorChannelMax = 0x1Fu;

inline constexpr u8 kActorFlagHidden = 0x40u;
inline constexpr u8 kActorInteractionPending = 0x01u;
inline constexpr u8 kActorInteractionFadeWhite = 0x02u;
inline constexpr u8 kActorInteractionFadeBlack = 0x04u;
inline constexpr usize kFadeStepHandlerCount = 2u;
inline constexpr u8 kFadeStepStart = 0u;
inline constexpr u8 kFadeStepUpdate = 1u;

inline constexpr usize kGameMember0CharIdOffset = 0x89u;
inline constexpr usize kGameMember0PosXOffset = 0x34u;
inline constexpr usize kGameMember0PosYOffset = 0x38u;

inline constexpr usize kBattleEncounterOffset = 0x0Au;
inline constexpr usize kBattleOutcomeOptionsOffset = 0x45u;
inline constexpr usize kBattleOutcomeResultOffset = 0x48u;
inline constexpr u8 kBattleOptKeepScroll = 0x02u;
inline constexpr u8 kBattleOptKeepBgm = 0x40u;
inline constexpr u32 kBattleResultNoBgm = 0x08u;
inline constexpr u8 kBattleEncRandom = 0u;

inline constexpr usize kAreaCameraAngleVxOffset = 0x00u;
inline constexpr usize kAreaCameraAngleVzOffset = 0x04u;
inline constexpr usize kAreaCameraScrollXOffset = 0x30u;
inline constexpr usize kAreaCameraScrollYOffset = 0x34u;
inline constexpr i16 kCameraRestAngleVx = -682;
inline constexpr i16 kCameraRestAngleVz = 0x200;

inline constexpr usize kSysThread0StateOffset = 0x60u;
inline constexpr usize kSysThread0SubstateOffset = 0x62u;
inline constexpr usize kSysThread0RequestOffset = 0x80u;

inline constexpr usize kSaveSceneEventModeOffset = 0x13u;
inline constexpr usize kSaveSceneEventStepOffset = 0x14u;
inline constexpr usize kSaveSceneEventSelectionOffset = 0x15u;
inline constexpr usize kSaveSceneEventTimerOffset = 0x16u;
inline constexpr usize kSaveSceneEventFlagsOffset = 0x650u;
inline constexpr usize kSaveBgmIdOffset = 0x751u;
inline constexpr usize kSaveReturnPointXOffset = 0x768u;
inline constexpr usize kSaveReturnPointYOffset = 0x76Cu;
inline constexpr usize kSaveReturnPointAreaIdOffset = 0x770u;

inline constexpr u8 kGameRequestIdle = 0u;
inline constexpr u8 kGameRequestMessage = 2u;
inline constexpr u16 kGameModeField = 2u;
inline constexpr u8 kGfxLayerFieldScene = 6u;
inline constexpr u8 kPartyOrderField = 0u;
inline constexpr u8 kBgmNone = 0xFFu;
inline constexpr usize kSndSeqStateSize = 0x600u;
inline constexpr usize kBgmTrackStride = 4u;
inline constexpr usize kBgmTrackSepSlotOffset = 2u;
inline constexpr usize kBgmTrackSequenceOffset = 3u;
inline constexpr u8 kSceneEventNone = 0u;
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

using VoidFn = void (*)();
using FreeFadeFn = void (*)(u8);
using AllocFadeFn = u8 (*)(u8*, i32, i32, i32, i32);
using AreaActionFn = void (*)(u8);
using SetStepsFn = void (*)(u16);
using ReadyFn = i32 (*)();
using BuildPartyFn = void (*)(u8);
using HeightSampleFn = i32 (*)(i32, i32);
using ScrollAdvanceFn = void (*)(i32);
using EncounterRollFn = void (*)(i32);
using SepReplayFn = void (*)(i16, i16);
using SeqSetVolFn = void (*)(u16, i32, i32, i32);
using SeqFadeInFn = void (*)(u16, i32, i32, i32);
using SetupPartyFn = void (*)(u8);
using RequestAreaChangeFn = void (*)(i32, i32, i32, i32);
using FlagFn = void (*)(u8*, i32);
using TestFlagFn = i32 (*)(const u8*, i32);
using ItemCountFn = i32 (*)(i32, i32, i32);
using StartMessageFn = void (*)(i32);

template <class T> [[nodiscard]] inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(&value, base + offset, sizeof(value));
    return value;
}

template <class T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(base + offset, &value, sizeof(value));
}

[[nodiscard]] inline u8* fade_slot_ptr(u8* fades, usize slot) noexcept {
    return fades + slot * kPaletteFadeStride;
}

inline void guard_and_dispatch_fade(u8* self, u8* current_actor, u8* fades, u8 clear_mask, const VoidFn* handlers,
                                    FreeFadeFn free_fade) {
    const u8 step = read_at<u8>(self, kActorVars1Offset);
    if (step >= kFadeStepHandlerCount) {
        const u8 slot = read_at<u8>(current_actor, kActorFadeSlotOffset);
        if (slot < kPaletteFadeCount) {
            const void* target = read_at<const void*>(fade_slot_ptr(fades, slot), kPaletteFadeTargetOffset);
            if (target == self) free_fade(slot);
        }
        const u8 flags = read_at<u8>(current_actor, kActorInteractionFlagsOffset);
        write_at<u8>(current_actor, kActorInteractionFlagsOffset, static_cast<u8>(flags & ~clear_mask));
        write_at<u8>(self, kActorModeOffset, read_at<u8>(self, kActorVars0Offset));
        write_at<u8>(self, kActorVars1Offset, kFadeStepStart);
        return;
    }
    handlers[step]();
}

inline void fade_start_white(u8* self, u8* current_actor, AllocFadeFn alloc_fade) {
    const u8 slot = alloc_fade(self, kColorChannelMax, kColorChannelMax, kColorChannelMax, 1);
    write_at<u8>(current_actor, kActorFadeSlotOffset, slot);
    const u8 flags = read_at<u8>(self, kActorFlagsOffset);
    write_at<u8>(self, kActorFlagsOffset, static_cast<u8>(flags & ~kActorFlagHidden));
    write_at<u8>(self, kActorVars1Offset, kFadeStepUpdate);
}

inline void fade_update_white(u8* self, u8* current_actor, u8* fades, FreeFadeFn free_fade) {
    const u8 slot = read_at<u8>(current_actor, kActorFadeSlotOffset);
    u8* entry = fade_slot_ptr(fades, slot);
    u8 r = read_at<u8>(entry, kPaletteFadeOffsetROffset);
    u8 g = read_at<u8>(entry, kPaletteFadeOffsetGOffset);
    u8 b = read_at<u8>(entry, kPaletteFadeOffsetBOffset);
    if (r != 0u) --r;
    if (g != 0u) --g;
    if (b != 0u) --b;
    write_at<u8>(entry, kPaletteFadeOffsetROffset, r);
    write_at<u8>(entry, kPaletteFadeOffsetGOffset, g);
    write_at<u8>(entry, kPaletteFadeOffsetBOffset, b);
    if (r + g + b == 0) {
        free_fade(slot);
        const u8 flags = read_at<u8>(current_actor, kActorInteractionFlagsOffset);
        write_at<u8>(current_actor, kActorInteractionFlagsOffset,
                     static_cast<u8>(flags & ~kActorInteractionFadeWhite));
        write_at<u8>(self, kActorModeOffset, read_at<u8>(self, kActorVars0Offset));
        write_at<u8>(self, kActorVars1Offset, kFadeStepStart);
    }
}

inline void fade_start_black(u8* self, u8* current_actor, AllocFadeFn alloc_fade) {
    const u8 slot = alloc_fade(self, 0, 0, 0, 1);
    write_at<u8>(current_actor, kActorFadeSlotOffset, slot);
    write_at<u8>(self, kActorVars1Offset, kFadeStepUpdate);
}

inline void fade_update_black(u8* self, u8* current_actor, u8* work_actor, u8* fades, FreeFadeFn free_fade) {
    const u8 slot = read_at<u8>(current_actor, kActorFadeSlotOffset);
    u8* entry = fade_slot_ptr(fades, slot);
    u8 r = read_at<u8>(entry, kPaletteFadeOffsetROffset);
    u8 g = read_at<u8>(entry, kPaletteFadeOffsetGOffset);
    u8 b = read_at<u8>(entry, kPaletteFadeOffsetBOffset);
    if (r < kColorChannelMax) ++r;
    if (g < kColorChannelMax) ++g;
    if (b < kColorChannelMax) ++b;
    write_at<u8>(entry, kPaletteFadeOffsetROffset, r);
    write_at<u8>(entry, kPaletteFadeOffsetGOffset, g);
    write_at<u8>(entry, kPaletteFadeOffsetBOffset, b);
    if (r + g + b == 3 * kColorChannelMax) {
        free_fade(slot);
        const u8 flags = read_at<u8>(work_actor, kActorInteractionFlagsOffset);
        write_at<u8>(work_actor, kActorInteractionFlagsOffset, static_cast<u8>(flags & ~kActorInteractionFadeBlack));
        write_at<u8>(self, kActorModeOffset, read_at<u8>(self, kActorVars0Offset));
        write_at<u8>(self, kActorVars1Offset, kFadeStepStart);
    }
}

inline void run_area_action(const u8* self, const u8* current_actor, u8* work_actor, const u8* game_state,
                            AreaActionFn run_action) {
    const u8 flags = read_at<u8>(self, kActorFlagsOffset);
    const u8 mode = read_at<u8>(self, kActorVars3Offset);
    const bool visible_dispatch = (flags & kActorFlagHidden) == 0u && (mode == 1u || mode == 3u || mode == 4u);
    const bool hidden_dispatch = (flags & kActorFlagHidden) != 0u && mode == 4u;
    const bool has_action = (read_at<u8>(current_actor, kActorActionIndexOffset) & 0x7Fu) != 0x7Fu;
    if (visible_dispatch || hidden_dispatch || has_action) {
        run_action(read_at<u8>(game_state, kGameMember0CharIdOffset));
        return;
    }
    const u8 interaction = read_at<u8>(work_actor, kActorInteractionFlagsOffset);
    write_at<u8>(work_actor, kActorInteractionFlagsOffset, static_cast<u8>(interaction & ~kActorInteractionPending));
}

struct ReturnFromBattleContext {
    u8* battle;
    u8* save_data;
    const u8* area_camera;
    const u8* area_camera_moving;
    u8* area_draw_mode;
    SetStepsFn set_encounter_steps;
    u16* game_mode;
    u16* game_entry_substate;
    u8* game_request;
    u8* seq_state_dst;
    const u8* seq_state_src;
    const i8* sep_voices;
    const u8* bgm_tracks;
    ReadyFn emi_is_ready;
    BuildPartyFn build_party;
    VoidFn place_field_members;
    HeightSampleFn height_sample;
    ScrollAdvanceFn scroll_advance;
    SepReplayFn sep_replay;
    SeqSetVolFn seq_set_vol;
    SeqFadeInFn seq_fade_in;
    EncounterRollFn encounter_roll;
    VoidFn update_post_battle;
    VoidFn run_party_anims;
    VoidFn run_interactions;
    VoidFn run_loading_frame;
};

inline void restore_field_bgm(const ReturnFromBattleContext& ctx) {
    const u8 bgm_id = read_at<u8>(ctx.save_data, kSaveBgmIdOffset);
    if (bgm_id == kBgmNone) return;
    std::memcpy(ctx.seq_state_dst, ctx.seq_state_src, kSndSeqStateSize);
    const u8* track = ctx.bgm_tracks + static_cast<usize>(bgm_id) * kBgmTrackStride;
    const u8 sep_slot = read_at<u8>(track, kBgmTrackSepSlotOffset);
    const u8 sequence = read_at<u8>(track, kBgmTrackSequenceOffset);
    const i8 voice = ctx.sep_voices[sep_slot];
    const u16 voice_u16 = static_cast<u16>(static_cast<i16>(voice));
    ctx.sep_replay(voice, sequence);
    ctx.seq_set_vol(voice_u16, sequence, 0, 0);
    ctx.seq_fade_in(voice_u16, sequence, 0x64, 8);
}

inline void return_from_battle(const ReturnFromBattleContext& ctx) {
    bool changed = false;
    if (*ctx.area_camera_moving == 0u && ctx.emi_is_ready() != 0) {
        *ctx.area_draw_mode = kGfxLayerFieldScene;
        ctx.build_party(kPartyOrderField);
        ctx.place_field_members();
        const u8 options = read_at<u8>(ctx.battle, kBattleOutcomeOptionsOffset);
        const u32 result = read_at<u32>(ctx.battle, kBattleOutcomeResultOffset);
        ctx.set_encounter_steps(0u);
        if ((options & kBattleOptKeepScroll) == 0u) {
            const i32 sx = read_at<i32>(ctx.area_camera, kAreaCameraScrollXOffset);
            const i32 sy = read_at<i32>(ctx.area_camera, kAreaCameraScrollYOffset);
            ctx.scroll_advance(ctx.height_sample(sx, sy));
        }
        if ((options & kBattleOptKeepBgm) == 0u && (result & kBattleResultNoBgm) == 0u) {
            restore_field_bgm(ctx);
        }
        write_at<u8>(ctx.battle, kBattleOutcomeOptionsOffset, 0u);
        write_at<u8>(ctx.battle, kBattleEncounterOffset, kBattleEncRandom);
        ctx.encounter_roll(0);
        ctx.update_post_battle();
        changed = true;
    }
    ctx.run_party_anims();
    ctx.run_interactions();
    ctx.run_loading_frame();
    if (changed) {
        *ctx.game_mode = kGameModeField;
        *ctx.game_entry_substate = 0u;
        *ctx.game_request = kGameRequestIdle;
    }
}

inline void camera_look_update(u16 game_entry_substate, const u8* area_camera, u8* sys_thread0, VoidFn orbit_by_pad,
                               VoidFn ease_to_rest, VoidFn run_loading_frame) {
    if (game_entry_substate == 0u) {
        orbit_by_pad();
    } else {
        ease_to_rest();
        if (read_at<i16>(area_camera, kAreaCameraAngleVxOffset) == kCameraRestAngleVx &&
            read_at<i16>(area_camera, kAreaCameraAngleVzOffset) == kCameraRestAngleVz) {
            write_at<u8>(sys_thread0, kSysThread0RequestOffset, kGameRequestIdle);
            write_at<u16>(sys_thread0, kSysThread0StateOffset, kGameModeField);
            write_at<u16>(sys_thread0, kSysThread0SubstateOffset, 0u);
        }
    }
    run_loading_frame();
}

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
            write_at<u16>(ctx.save_data, kSaveSceneEventTimerOffset, 16u);
            write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 3);
        }
        return;
    case 3: {
        const u16 timer = static_cast<u16>(read_at<u16>(ctx.save_data, kSaveSceneEventTimerOffset) - 1u);
        write_at<u16>(ctx.save_data, kSaveSceneEventTimerOffset, timer);
        if (timer == 0u) {
            request_mine_destination(sel, ctx.request_area_change);
            write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 4);
        }
        return;
    }
    case 4:
        if (ctx.script_vars[3] == 0x31u) {
            ctx.script_vars[3] = 0u;
            ctx.clear_script_active();
            u8* event_flags = ctx.save_data + kSaveSceneEventFlagsOffset;
            ctx.clear_flag(event_flags, 30);
            ctx.clear_flag(event_flags, 31);
            write_at<u8>(ctx.save_data, kSaveSceneEventModeOffset, kSceneEventNone);
            write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 0);
            write_at<u8>(ctx.save_data, kSaveSceneEventSelectionOffset, 0u);
        }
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
            const u8* event_flags = ctx.save_data + kSaveSceneEventFlagsOffset;
            i32 seed = 0xB9;
            for (i32 bit = 0xFF; bit >= 246; --bit, --seed) {
                if (ctx.test_flag(event_flags, bit) != 0) break;
            }
            write_at<i32>(ctx.save_data, kSaveReturnPointXOffset,
                          read_at<i32>(ctx.game_state, kGameMember0PosXOffset));
            write_at<i32>(ctx.save_data, kSaveReturnPointYOffset,
                          read_at<i32>(ctx.game_state, kGameMember0PosYOffset));
            write_at<u16>(ctx.save_data, kSaveReturnPointAreaIdOffset, read_at<u16>(ctx.game_area, 0u));
            ctx.request_area_change(seed & 0xFFFF, 67 << 16, 22 << 16, kFacingDownRight);
            *ctx.area_walk_flags = static_cast<u16>(*ctx.area_walk_flags | kAreaWalkEntryPending);
            ctx.clear_script_active();
            write_at<u8>(ctx.save_data, kSaveSceneEventModeOffset, kSceneEventNone);
            write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 0);
        }
        return;
    default:
        return;
    }
}

} // namespace bof3::state_mode_ops
