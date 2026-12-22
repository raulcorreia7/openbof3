#pragma once

#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/domain/state/scene_events.hpp>
#include <bof3/types.hpp>

#include <cstring>

namespace bof3::domain::battle {

inline constexpr usize kBattleEncounterOffset = 0x0Au;
inline constexpr usize kBattleOutcomeOptionsOffset = 0x45u;
inline constexpr usize kBattleOutcomeResultOffset = 0x48u;
inline constexpr u8 kBattleOptKeepScroll = 0x02u;
inline constexpr u8 kBattleOptKeepBgm = 0x40u;
inline constexpr u32 kBattleResultNoBgm = 0x08u;
inline constexpr u8 kBattleEncRandom = 0u;

inline constexpr usize kAreaCameraScrollXOffset = 0x30u;
inline constexpr usize kAreaCameraScrollYOffset = 0x34u;

inline constexpr u8 kGameRequestIdle = 0u;
inline constexpr u16 kGameModeField = 2u;
inline constexpr u8 kGfxLayerFieldScene = 6u;
inline constexpr u8 kPartyOrderField = 0u;
inline constexpr u8 kBgmNone = 0xFFu;
inline constexpr usize kSndSeqStateSize = 0x600u;
inline constexpr usize kBgmTrackStride = 4u;
inline constexpr usize kBgmTrackSepSlotOffset = 2u;
inline constexpr usize kBgmTrackSequenceOffset = 3u;

using SetStepsFn = void (*)(u16);
using ReadyFn = i32 (*)();
using BuildPartyFn = void (*)(u8);
using HeightSampleFn = i32 (*)(i32, i32);
using ScrollAdvanceFn = void (*)(i32);
using EncounterRollFn = void (*)(i32);
using SepReplayFn = void (*)(i16, i16);
using SeqSetVolFn = void (*)(u16, i32, i32, i32);
using SeqFadeInFn = void (*)(u16, i32, i32, i32);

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
    state::VoidFn place_field_members;
    HeightSampleFn height_sample;
    ScrollAdvanceFn scroll_advance;
    SepReplayFn sep_replay;
    SeqSetVolFn seq_set_vol;
    SeqFadeInFn seq_fade_in;
    EncounterRollFn encounter_roll;
    state::VoidFn update_post_battle;
    state::VoidFn run_party_anims;
    state::VoidFn run_interactions;
    state::VoidFn run_loading_frame;
};

inline void restore_field_bgm(const ReturnFromBattleContext& ctx) {
    const u8 bgm_id = state::read_at<u8>(ctx.save_data, state::kSaveBgmIdOffset);
    if (bgm_id == kBgmNone) return;
    std::memcpy(ctx.seq_state_dst, ctx.seq_state_src, kSndSeqStateSize);
    const u8* track = ctx.bgm_tracks + static_cast<usize>(bgm_id) * kBgmTrackStride;
    const u8 sep_slot = state::read_at<u8>(track, kBgmTrackSepSlotOffset);
    const u8 sequence = state::read_at<u8>(track, kBgmTrackSequenceOffset);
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
        const u8 options = state::read_at<u8>(ctx.battle, kBattleOutcomeOptionsOffset);
        const u32 result = state::read_at<u32>(ctx.battle, kBattleOutcomeResultOffset);
        ctx.set_encounter_steps(0u);
        if ((options & kBattleOptKeepScroll) == 0u) {
            const i32 sx = state::read_at<i32>(ctx.area_camera, kAreaCameraScrollXOffset);
            const i32 sy = state::read_at<i32>(ctx.area_camera, kAreaCameraScrollYOffset);
            ctx.scroll_advance(ctx.height_sample(sx, sy));
        }
        if ((options & kBattleOptKeepBgm) == 0u && (result & kBattleResultNoBgm) == 0u) {
            restore_field_bgm(ctx);
        }
        state::write_at<u8>(ctx.battle, kBattleOutcomeOptionsOffset, 0u);
        state::write_at<u8>(ctx.battle, kBattleEncounterOffset, kBattleEncRandom);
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

} // namespace bof3::domain::battle
