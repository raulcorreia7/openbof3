#pragma once

#include <bof3/domain/actor/actor_layout.hpp>

namespace bof3::domain::actor {

inline constexpr u8 kSoundOpPlaySE = 0xB0u;
inline constexpr u8 kSoundOpPlaySEPage1 = 0xB1u;
inline constexpr u8 kSoundOpPlaySEPage2 = 0xB2u;
inline constexpr u8 kSoundOpPlaySEPage3 = 0xB3u;
inline constexpr u8 kSoundOpPlayBGM = 0xB4u;
inline constexpr u8 kSoundOpFadeOutBGM = 0xB5u;
inline constexpr u8 kSoundOpPlaySeq = 0xB8u;
inline constexpr u8 kSoundOpStopSeq = 0xB9u;
inline constexpr u8 kSoundOpFadeInSeq = 0xBAu;
inline constexpr u8 kSoundOpStartDecrescendo = 0xBBu;
inline constexpr u8 kSoundOpQueueSEVol = 0xBCu;
inline constexpr u8 kSoundOpPlayCue = 0xBDu;
inline constexpr u8 kSoundOpStartBGM = 0xBEu;
inline constexpr i32 kBGMCueLevelDefault = 100;
inline constexpr i32 kBGMCueShapeDefault = 8;

struct SoundOpsContext {
    I32Fn se_play = nullptr;
    I32TripleFn bgm_play = nullptr;
    I32TripleFn bgm_fade_out = nullptr;
    I32TripleFn bgm_start = nullptr;
    I32QuadFn seq_play = nullptr;
    I32PairFn seq_stop = nullptr;
    I32QuadFn seq_fade_in = nullptr;
    I32QuadFn start_decrescendo = nullptr;
    I32TripleFn se_queue_volume = nullptr;
    I32PairFn play_cue_by_distance = nullptr;
};

inline void run_sound_se_opcode(u8 op, const u8* base, u16& cursor, I32Fn se_play) {
    const i32 page = (op - kSoundOpPlaySE) << 8;
    se_play(read_arg8(base, cursor, 1u) | page);
    cursor = static_cast<u16>(cursor + 1u);
}

inline void run_sound_bgm_opcode(u8 op, const u8* base, u16& cursor, const SoundOpsContext& ctx) {
    const i32 id = read_arg8(base, cursor, 1u);
    if (op == kSoundOpPlayBGM) {
        ctx.bgm_play(id, kBGMCueLevelDefault, kBGMCueShapeDefault);
    } else if (op == kSoundOpFadeOutBGM) {
        ctx.bgm_fade_out(id, kBGMCueLevelDefault, kBGMCueShapeDefault);
    } else {
        ctx.bgm_start(id, kBGMCueLevelDefault, kBGMCueShapeDefault);
    }
    cursor = static_cast<u16>(cursor + 1u);
}

inline void run_sound_seq_opcode(u8 op, const u8* base, u16& cursor, const SoundOpsContext& ctx) {
    if (op == kSoundOpPlaySeq) {
        const i32 v = read_arg8(base, cursor, 3u);
        ctx.seq_play(read_arg8(base, cursor, 1u), read_arg8(base, cursor, 2u), v, v);
        cursor = static_cast<u16>(cursor + 3u);
    } else if (op == kSoundOpStopSeq) {
        ctx.seq_stop(read_arg8(base, cursor, 1u), read_arg8(base, cursor, 2u));
        cursor = static_cast<u16>(cursor + 2u);
    } else if (op == kSoundOpFadeInSeq) {
        ctx.seq_fade_in(read_arg8(base, cursor, 1u), read_arg8(base, cursor, 2u), read_arg8(base, cursor, 3u),
                        read_arg8(base, cursor, 4u));
        cursor = static_cast<u16>(cursor + 4u);
    } else if (op == kSoundOpStartDecrescendo) {
        ctx.start_decrescendo(read_arg8(base, cursor, 1u), read_arg8(base, cursor, 2u), read_arg8(base, cursor, 3u),
                              read_arg8(base, cursor, 4u));
        cursor = static_cast<u16>(cursor + 4u);
    }
}

inline void run_sound_opcode(u8* state, const u8* base, const SoundOpsContext& ctx) {
    u16 cursor = read_at<u16>(state, kScriptCursorOffset);
    const u8 op = base[cursor];
    if (op >= kSoundOpPlaySE && op <= kSoundOpPlaySEPage3) {
        run_sound_se_opcode(op, base, cursor, ctx.se_play);
    } else if (op == kSoundOpPlayBGM || op == kSoundOpFadeOutBGM || op == kSoundOpStartBGM) {
        run_sound_bgm_opcode(op, base, cursor, ctx);
    } else if (op >= kSoundOpPlaySeq && op <= kSoundOpStartDecrescendo) {
        run_sound_seq_opcode(op, base, cursor, ctx);
    } else if (op == kSoundOpQueueSEVol) {
        ctx.se_queue_volume(read_arg16(base, cursor, 1u), read_arg8(base, cursor, 3u), read_arg8(base, cursor, 4u));
        cursor = static_cast<u16>(cursor + 4u);
    } else if (op == kSoundOpPlayCue) {
        ctx.play_cue_by_distance(read_arg16(base, cursor, 1u), read_arg8(base, cursor, 3u));
        cursor = static_cast<u16>(cursor + 3u);
    }
    write_at<u16>(state, kScriptCursorOffset, cursor);
}

} // namespace bof3::domain::actor
