#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <cstring>

namespace bof3::area_scene_ops {

// Verified LP64 offsets for Actor, PartyMember, GameState, AreaLoad, SaveData, and GameArea.
inline constexpr usize kActorStride = 0xA8u;
inline constexpr usize kActorFlagsOffset = 0x00u;
inline constexpr usize kActorModeOffset = 0x01u;
inline constexpr usize kActorStepOffset = 0x02u;
inline constexpr usize kActorVarsOffset = 0x03u;
inline constexpr usize kActorDirectionOffset = 0x08u;
inline constexpr usize kActorTimerOffset = 0x09u;
inline constexpr usize kActorParamOffset = 0x0Bu;
inline constexpr usize kActorVelXOffset = 0x0Cu;
inline constexpr usize kActorVelYOffset = 0x10u;
inline constexpr usize kActorVelZOffset = 0x14u;
inline constexpr usize kActorActiveFlagsOffset = 0x24u;
inline constexpr usize kActorSheetPageOffset = 0x25u;
inline constexpr usize kActorSheetRowOffset = 0x26u;
inline constexpr usize kActorClutSelectOffset = 0x27u;
inline constexpr usize kActorPalette8BitOffset = 0x28u;
inline constexpr usize kActorDrawLayerOffset = 0x29u;
inline constexpr usize kActorRotationOffset = 0x2Bu;
inline constexpr usize kActorScriptSectionOffset = 0x2Cu;
inline constexpr usize kActorPosXOffset = 0x34u;
inline constexpr usize kActorPosYOffset = 0x38u;
inline constexpr usize kActorPosZOffset = 0x3Cu;
inline constexpr usize kActorPosZIntOffset = 0x3Eu;
inline constexpr usize kActorScaleXOffset = 0x40u;
inline constexpr usize kActorScaleYOffset = 0x44u;
inline constexpr usize kActorScaleFlagOffset = 0x48u;
inline constexpr usize kActorSpriteSectionOffset = 0x50u;
inline constexpr usize kActorRange54TableOffset = 0x60u;
inline constexpr usize kActorTintFlagsOffset = 0x6Cu;
inline constexpr usize kActorTintROffset = 0x6Du;
inline constexpr usize kActorTintGOffset = 0x6Eu;
inline constexpr usize kActorTintBOffset = 0x6Fu;
inline constexpr usize kActorVoiceFlagsRawOffset = 0x80u;
inline constexpr usize kActorInteractionFlagsOffset = 0x84u;

inline constexpr usize kPartyMemberStride = 0x150u;
inline constexpr usize kPartyMemberFlagsOffset = 0x00u;
inline constexpr usize kPartyMemberChrOffset = 0x84u;
inline constexpr usize kPartyMemberFieldCounterOffset = 0x12Cu;
inline constexpr usize kPartyMemberTurnHpChangeOffset = 0x12Cu;
inline constexpr usize kPartyMemberStatusFieldFlagsOffset = 0x13Cu;
inline constexpr usize kPartyMemberCharIndexOffset = 0x14Cu;
inline constexpr usize kCharacterStride = 0xA4u;
inline constexpr usize kCharacterStatusOffset = 0x0Cu;

inline constexpr usize kGameCurrentOffset = 0x3F0u;
inline constexpr usize kGamePartySizeOffset = 0x3F8u;
inline constexpr usize kGameFlagsOffset = 0x3FCu;
inline constexpr usize kGameWalkFlagsOffset = 0x3FEu;
inline constexpr usize kGameIndicatorOffset = 0x410u;

inline constexpr usize kSaveAutoRunOffset = 0x7Eu;
inline constexpr usize kSaveCharactersOffset = 0x90u;
inline constexpr usize kSaveSceneFlagRowsOffset = 0x5B0u;
inline constexpr usize kSavePartyOrderOffset = 0x682u;
inline constexpr usize kSaveBgmIdOffset = 0x751u;
inline constexpr usize kSaveSceneEventModeOffset = 0x13u;
inline constexpr usize kSaveSceneEventStepOffset = 0x14u;
inline constexpr usize kSaveSceneEventSelectionOffset = 0x15u;

inline constexpr usize kGameAreaIdOffset = 0x00u;
inline constexpr usize kGameAreaReqAreaIdOffset = 0x10u;
inline constexpr usize kGameAreaReqXOffset = 0x14u;
inline constexpr usize kGameAreaReqCellXOffset = 0x16u;
inline constexpr usize kGameAreaReqYOffset = 0x18u;
inline constexpr usize kGameAreaReqCellYOffset = 0x1Au;
inline constexpr usize kGameAreaReqFacingOffset = 0x1Cu;
inline constexpr usize kGameAreaReqTypeOffset = 0x1Du;
inline constexpr usize kGameAreaPrevSelectionOffset = 0x1Fu;

inline constexpr usize kAreaLoadExitsOffset = 0x40u;
inline constexpr usize kAreaLoadExitListsOffset = 0x48u;
inline constexpr usize kAreaLoadExitCountsOffset = 0x50u;
inline constexpr usize kAreaLoadLastExitOffset = 0x60u;

inline constexpr usize kLocaleStride = 0x0Cu;
inline constexpr usize kLocaleChoiceStride = 0x0Au;
inline constexpr usize kSceneActorDefStride = 0x08u;
inline constexpr usize kMusicChoiceStride = 0x10u;
inline constexpr usize kSysThreadStride = 0x90u;
inline constexpr usize kWindowEffectThreadStateOffset = 2u * kSysThreadStride;
inline constexpr usize kThread0StateOffset = 0x60u;
inline constexpr usize kThread0SubstateOffset = 0x62u;
inline constexpr usize kThread0RequestOffset = 0x80u;

inline constexpr usize kScratchByte0Offset = 0x00u;
inline constexpr usize kScratchByte1Offset = 0x01u;
inline constexpr usize kScratchWord2Offset = 0x08u;
inline constexpr usize kScratchWord3Offset = 0x0Cu;
inline constexpr usize kScratchSelfOffset = 0x48u;

inline constexpr u32 kArenaScenesAddr = 0x800E3800u;
inline constexpr u32 kCharSpritesBaseAddr = 0x8003B800u;
inline constexpr u32 kPaletteStageAddr = 0x80035600u;

inline constexpr u8 kActorFlagInUse = 0x01u;
inline constexpr u8 kActorFlagHidden = 0x40u;
inline constexpr u8 kActorActiveReady = 0x40u;
inline constexpr u8 kActorInteractionPending = 0x01u;
inline constexpr u8 kPartyActorCount = 4u;
inline constexpr i8 kActorTotalCount = 34;
inline constexpr u8 kPaletteTypeCells2 = 2u;
inline constexpr u8 kPartyMemberOccupied = 1u;
inline constexpr u8 kStatusPoisoned = 0x80u;
inline constexpr u8 kGameRequestMessage = 2u;
inline constexpr u8 kGameRequestAreaChange = 5u;
inline constexpr u8 kGameRequestShop = 6u;
inline constexpr u8 kGameRequestSceneCamera = 9u;
inline constexpr u16 kGameModeField = 2u;
inline constexpr u16 kGameModeShop = 7u;
inline constexpr u8 kAreaDrawAllFlags = 0x1Fu;
inline constexpr u8 kUiModeFadeOut = 0u;
inline constexpr u8 kUiModeFadeIn = 1u;
inline constexpr u16 kPadStart = 0x0800u;
inline constexpr u8 kFacingUpRight = 2u;
inline constexpr u8 kFacingDownLeft = 6u;
inline constexpr u8 kSceneEventNone = 0u;
inline constexpr usize kSceneFlagRowBytes = 8u;

using VoidFn = void (*)();
using PtrFn = void (*)(u8*);
using U8Fn = void (*)(u8);
using I32Fn = i32 (*)();
using I32VoidFn = void (*)(i32);
using PairI32Fn = i8 (*)(i32, i32);
using ZeroI8Fn = i8 (*)();
using TestFlagFn = i32 (*)(const u8*, i32);
using FindZoneFn = const u8* (*)(i16, i16, u16);
using HeightReadStepFn = i32 (*)(i32, i32, i32);
using HeightReadFn = void (*)(i32, i32);
using PaletteLoadFn = void (*)(u8*, i32);
using AllocFadeFn = i32 (*)(u8*, i32, i32, i32, i32);
using HostPtrFn = void* (*)(u32);
using RotTransFn = void (*)(const i16*, i32*, long*);

struct FacingOffset32 {
    i32 x;
    i32 y;
};

template <class T> [[nodiscard]] inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(static_cast<void*>(&value), base + offset, sizeof(value));
    return value;
}

template <class T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(base + offset, static_cast<const void*>(&value), sizeof(value));
}

[[nodiscard]] inline i32 abs_i32(i32 value) noexcept {
    return value < 0 ? static_cast<i32>(-static_cast<u32>(value)) : value;
}

inline void update_party_actors(u8* party_actors, PtrFn set_self, VoidFn project_for_draw) {
    for (u8 i = 0u; i < kPartyActorCount; ++i) {
        u8* work = party_actors + static_cast<usize>(i) * kActorStride;
        set_self(work);
        const u8 flags = read_at<u8>(work, kActorFlagsOffset);
        if ((flags & kActorFlagInUse) != 0u && (flags & kActorFlagHidden) == 0u) {
            project_for_draw();
        }
    }
}

inline void step_party_actors(u8* party_actors, u8** current_actor, const PtrFn* mode_handlers, PtrFn set_self,
                              PtrFn start_message, PtrFn end_interaction, VoidFn run_area_action) {
    for (u8 i = 0u; i < kPartyActorCount; ++i) {
        u8* rec = party_actors + static_cast<usize>(i) * kActorStride;
        set_self(rec);
        *current_actor = rec;
        if ((read_at<u8>(rec, kActorFlagsOffset) & kActorFlagInUse) == 0u) {
            continue;
        }
        if (read_at<u8>(rec, kActorTimerOffset) == 0u) {
            const u8 ctrl = read_at<u8>(rec, kActorInteractionFlagsOffset);
            if ((ctrl & 0x20u) != 0u) {
                if ((ctrl & 0x80u) != 0u) {
                    start_message(rec + kActorInteractionFlagsOffset);
                } else {
                    end_interaction(rec);
                }
                continue;
            }
        }
        if ((read_at<u8>(*current_actor, kActorInteractionFlagsOffset) & kActorInteractionPending) != 0u) {
            run_area_action();
            continue;
        }
        mode_handlers[read_at<u8>(rec, kActorModeOffset)](rec);
    }
}

[[nodiscard]] inline i32 scene_select_record(u8* self, i32 wanted_id, const u8* scene_defs, const u8* scene_flag_pairs,
                                             HostPtrFn host_ptr) {
    const i32 count = *static_cast<const u8*>(host_ptr(kArenaScenesAddr));
    if (count <= 0) {
        return 1;
    }
    const u16 wanted = static_cast<u16>(wanted_id & 0xFFFF);
    for (i32 i = 0; i < count; ++i) {
        const u8* def = scene_defs + static_cast<usize>(i) * kSceneActorDefStride;
        const u16 id = read_at<u16>(def, 0x00u);
        if (id == wanted) {
            write_at<u8>(self, kActorSheetPageOffset, def[4]);
            write_at<u8>(self, kActorSheetRowOffset, def[5]);
            write_at<u8>(self, kActorClutSelectOffset, static_cast<u8>(read_at<u16>(def, 2u)));
            write_at<u8>(self, kActorPalette8BitOffset, def[6]);
            write_at<u16>(self, kActorScriptSectionOffset, def[7]);
            const usize pair_off = static_cast<usize>(id) * 2u;
            write_at<u32>(self, kActorVoiceFlagsRawOffset, scene_flag_pairs[pair_off]);
            write_at<u8>(self, kActorRotationOffset, scene_flag_pairs[pair_off + 1u]);
            return 0;
        }
    }
    return 1;
}

[[nodiscard]] inline i8 find_overlapping_actor(const u8* self, const u8* actors) noexcept {
    const i32 sx = read_at<i32>(self, kActorPosXOffset);
    const i32 sy = read_at<i32>(self, kActorPosYOffset);
    const i16 sz = read_at<i16>(self, kActorPosZIntOffset);
    for (i8 i = 0; i < kActorTotalCount; ++i) {
        const u8* other = actors + static_cast<usize>(i) * kActorStride;
        if (other == self || (read_at<u8>(other, kActorFlagsOffset) & kActorFlagInUse) == 0u ||
            (read_at<u8>(other, kActorActiveFlagsOffset) & kActorActiveReady) == 0u ||
            read_at<u8>(other, kActorVarsOffset + 3u) != 0x0Au) {
            continue;
        }
        const auto* table = read_at<const u8*>(other, kActorRange54TableOffset);
        if ((table[3] & 0x10u) != 0u) {
            continue;
        }
        const i32 range = static_cast<i32>(static_cast<u32>(static_cast<i8>(table[2])) << 15);
        if (range < abs_i32(sx - read_at<i32>(other, kActorPosXOffset)) ||
            range < abs_i32(sy - read_at<i32>(other, kActorPosYOffset))) {
            continue;
        }
        if (abs_i32(sz - read_at<i16>(other, kActorPosZIntOffset)) < 769) {
            return i;
        }
    }
    return -1;
}

struct SceneCameraContext {
    u8* self{};
    u8* game{};
    u8* game_area{};
    u8* sys_threads{};
    const u8* save_data{};
    i32* scroll_target_x{};
    i32* scroll_target_y{};
    i32* camera_height{};
    u16* camera_speed{};
    i16* camera_height_delta{};
    u16 pad_pressed{};
    u16 game_input{};
    u16 view_mask{};
    u16 run_mask{};
    const FacingOffset32* facing_step_offsets{};
    I32Fn get_input{};
    I32Fn step_walk{};
    VoidFn run_walk{};
    VoidFn check_walk_height{};
    VoidFn movement_update{};
};

inline void scene_init(u8* self, u8* game) noexcept {
    u8* leader = game;
    write_at<u8>(self, kActorVarsOffset + 2u, 0u);
    write_at<u8>(self, kActorParamOffset, read_at<u8>(leader, kPartyMemberStatusFieldFlagsOffset));
    u8* current = read_at<u8*>(game, kGameCurrentOffset);
    write_at<u8>(current, kPartyMemberTurnHpChangeOffset, 3u);
    write_at<i32>(self, kActorPosXOffset, read_at<i32>(leader, kActorPosXOffset));
    write_at<i32>(self, kActorPosYOffset, read_at<i32>(leader, kActorPosYOffset));
    write_at<i32>(self, kActorPosZOffset, read_at<i32>(leader, kActorPosZOffset));
    write_at<u8>(self, kActorModeOffset, static_cast<u8>(read_at<u8>(self, kActorModeOffset) + 1u));
}

inline void scene_camera_stop_actor(const SceneCameraContext& ctx) noexcept {
    write_at<u8>(ctx.self, kActorTimerOffset, 0u);
    write_at<i32>(ctx.self, kActorVelXOffset, 0);
    write_at<i32>(ctx.self, kActorVelYOffset, 0);
    write_at<i32>(ctx.self, kActorVelZOffset, 0);
    *ctx.camera_speed = 0u;
    *ctx.camera_height_delta = 0;
    write_at<u8>(ctx.self, kActorModeOffset, 1u);
}

inline void scene_camera_start_ease(u8* current, const SceneCameraContext& ctx) noexcept {
    i32 dx = abs_i32(*ctx.scroll_target_x - read_at<i32>(current, kActorPosXOffset));
    const i32 dy = abs_i32(*ctx.scroll_target_y - read_at<i32>(current, kActorPosYOffset));
    *ctx.camera_speed = 0x20u;
    *ctx.scroll_target_x = read_at<i32>(current, kActorPosXOffset);
    *ctx.scroll_target_y = read_at<i32>(current, kActorPosYOffset);
    dx = std::max(dx, dy);
    const u8 steps = static_cast<u8>(static_cast<u32>(dx) >> 13);
    const i16 rise = static_cast<i16>(read_at<i16>(current, kActorPosZIntOffset) - *ctx.camera_height);
    *ctx.camera_height_delta = steps != 0u ? static_cast<i16>(rise / steps) : i16{0};
    write_at<u8>(current, kPartyMemberFieldCounterOffset, 3u);
    write_at<u8>(ctx.self, kActorFlagsOffset,
                 static_cast<u8>(read_at<u8>(ctx.self, kActorFlagsOffset) | kActorFlagHidden));
    write_at<u8>(ctx.self, kActorModeOffset, 3u);
}

inline void scene_camera_walk_step(u8* current, const SceneCameraContext& ctx) {
    const u8 dir = read_at<u8>(ctx.self, kActorDirectionOffset);
    const i32 dx = abs_i32(read_at<i32>(ctx.game, kActorPosXOffset) -
                           (read_at<i32>(ctx.self, kActorPosXOffset) + ctx.facing_step_offsets[dir].x));
    const i32 dy = abs_i32(read_at<i32>(ctx.game, kActorPosYOffset) -
                           (read_at<i32>(ctx.self, kActorPosYOffset) + ctx.facing_step_offsets[dir].y));
    const u8 req = read_at<u8>(ctx.sys_threads, kThread0RequestOffset);
    if (dx > (6 << 16) || dy > (6 << 16) || req == kGameRequestAreaChange) {
        scene_camera_stop_actor(ctx);
        return;
    }
    const u8 auto_run = read_at<u8>(ctx.save_data, kSaveAutoRunOffset);
    const bool run_held = (ctx.game_input & ctx.run_mask) != 0u;
    const bool running = run_held ? (auto_run != 1u) : (auto_run != 0u);
    write_at<u8>(current, kPartyMemberFieldCounterOffset, running ? 4u : 3u);
    ctx.run_walk();
    ctx.check_walk_height();
    write_at<u8>(ctx.self, kActorTimerOffset, static_cast<u8>(read_at<u8>(ctx.self, kActorTimerOffset) - 1u));
    ctx.movement_update();
    write_at<u8>(ctx.self, kActorModeOffset, 2u);
}

inline void scene_camera_update(const SceneCameraContext& ctx) {
    u8* current = read_at<u8*>(ctx.game, kGameCurrentOffset);
    if ((ctx.pad_pressed & kPadStart) != 0u) {
        scene_camera_start_ease(current, ctx);
        return;
    }
    if ((ctx.game_input & ctx.view_mask) != 0u) {
        write_at<u8>(current, kPartyMemberFieldCounterOffset, 3u);
        write_at<u16>(ctx.sys_threads, kThread0SubstateOffset,
                      static_cast<u16>(read_at<u16>(ctx.sys_threads, kThread0SubstateOffset) + 1u));
        write_at<u8>(ctx.self, kActorModeOffset, 1u);
        write_at<u8>(ctx.self, kActorStepOffset, 0u);
        return;
    }
    if ((ctx.get_input() & 0xFF) == 0) {
        write_at<u8>(current, kPartyMemberFieldCounterOffset, 3u);
        scene_camera_stop_actor(ctx);
    } else if (ctx.step_walk() == 0) {
        scene_camera_walk_step(current, ctx);
    } else {
        write_at<u8>(current, kPartyMemberFieldCounterOffset, 3u);
        write_at<u8>(ctx.self, kActorTimerOffset, 0u);
        write_at<u8>(ctx.self, kActorModeOffset, 1u);
    }
    write_at<u8>(ctx.sys_threads, kThread0RequestOffset, kGameRequestSceneCamera);
    write_at<u16>(ctx.game, kGameWalkFlagsOffset,
                  static_cast<u16>(read_at<u16>(ctx.game, kGameWalkFlagsOffset) & 0x1Fu));
}

struct CellHookEntry {
    u16 area_id{};
    PairI32Fn fn{};
};

[[nodiscard]] inline i8 run_cell_hook(i32 entry_x, i32 entry_y, u16 area_id, PairI32Fn test_return_point,
                                      ZeroI8Fn lighthouse_hook, const CellHookEntry* entries, usize count) {
    if ((test_return_point(entry_x, entry_y) & 0xFF) != 0) {
        return 1;
    }
    if (area_id == 0x4Cu) {
        return lighthouse_hook();
    }
    for (usize i = 0u; i < count; ++i) {
        if (entries[i].area_id == area_id) {
            return entries[i].fn(entry_x, entry_y);
        }
    }
    return 0;
}

inline void pick_entry_request_type(u8* game_area, const u16* world_map_area_ids) noexcept {
    const u16 area_id = read_at<u16>(game_area, kGameAreaReqAreaIdOffset);
    for (usize i = 0u; i < 11u; ++i) {
        if (area_id == world_map_area_ids[i]) {
            write_at<u8>(game_area, kGameAreaReqTypeOffset, 11u);
            return;
        }
    }
    write_at<u8>(game_area, kGameAreaReqTypeOffset, kUiModeFadeIn);
}

inline void select_entry_music(i16 x, i16 y, u16 area_id, const u8* game, u8* game_area, const u8* save_data,
                               const u8* music_choices, FindZoneFn find_zone, TestFlagFn test_flag) {
    u8 result = 0u;
    if ((read_at<u16>(game, kGameFlagsOffset) & 0x80u) != 0u) {
        result = read_at<u8>(save_data, kSaveBgmIdOffset);
    } else {
        const u8* zone = find_zone(x, y, area_id);
        if (zone[7] == 0u) {
            result = zone[6];
        } else {
            const u8* choice = music_choices + static_cast<usize>(zone[6]) * kMusicChoiceStride;
            const i32 limit = choice[8];
            const u8* entry = read_at<const u8*>(choice, 0x00u);
            const u8* table = save_data + kSaveSceneFlagRowsOffset;
            for (i32 done = 0; done < limit; ++done, entry += 3) {
                if (test_flag(table + static_cast<usize>(entry[1]) * kSceneFlagRowBytes, entry[2]) != 0) {
                    break;
                }
            }
            result = entry[0];
        }
    }
    write_at<u8>(game_area, kGameAreaPrevSelectionOffset, result);
}

struct LinkRequestContext {
    u8* game;
    u8* game_area;
    u8* scratchpad;
    const u8* save_data;
    const u8* area_load;
    const u16* world_map_area_ids;
    const u8* music_choices;
    TestFlagFn test_flag;
    FindZoneFn find_zone;
};

[[nodiscard]] inline bool link_matches_cell(const u8* link, i32 cell_x, i32 cell_y) noexcept {
    const u8 cx = link[0];
    const u8 cy = link[1];
    const u8 mode = link[8];
    for (i32 i = static_cast<i32>(link[9]) - 1; i >= 0; --i) {
        const bool hit = mode != 0u ? ((cell_x & 0xFF) == cx && (cell_y & 0xFF) == cy + i)
                                    : ((cell_x & 0xFF) == cx + i && (cell_y & 0xFF) == cy);
        if (hit) {
            return true;
        }
    }
    return false;
}

inline void apply_link_destination(const u8* link, const LinkRequestContext& ctx) {
    const u16 key = read_at<u16>(link, 2u);
    if (key == 0xFFFFu) {
        const u16 idx = read_at<u16>(link, 4u);
        const auto* lists = read_at<const u8* const*>(ctx.area_load, kAreaLoadExitListsOffset);
        const auto* counts = read_at<const u8*>(ctx.area_load, kAreaLoadExitCountsOffset);
        const u8* choice = lists[idx];
        const i32 count = counts[idx];
        const u8* flag_rows = ctx.save_data + kSaveSceneFlagRowsOffset;
        for (i32 n = 0; n < count; ++n, choice += kLocaleChoiceStride) {
            if (ctx.test_flag(flag_rows + static_cast<usize>(choice[6]) * kSceneFlagRowBytes, choice[7]) != 0) {
                break;
            }
        }
        write_at<u16>(ctx.game_area, kGameAreaReqAreaIdOffset, read_at<u16>(choice, 0u));
        write_at<u32>(ctx.game_area, kGameAreaReqXOffset,
                      (static_cast<u32>(read_at<u16>(choice, 2u)) << 8) & 0xFF8000u);
        write_at<u32>(ctx.game_area, kGameAreaReqYOffset,
                      (static_cast<u32>(read_at<u16>(choice, 4u)) << 8) & 0xFF8000u);
        write_at<u8>(ctx.game_area, kGameAreaReqFacingOffset, choice[8]);
    } else {
        write_at<u16>(ctx.game_area, kGameAreaReqAreaIdOffset, key);
        write_at<u32>(ctx.game_area, kGameAreaReqXOffset, (static_cast<u32>(read_at<u16>(link, 4u)) << 8) & 0xFF8000u);
        write_at<u32>(ctx.game_area, kGameAreaReqYOffset, (static_cast<u32>(read_at<u16>(link, 6u)) << 8) & 0xFF8000u);
        write_at<u8>(ctx.game_area, kGameAreaReqFacingOffset, link[10]);
    }
    const u8 facing = read_at<u8>(ctx.game_area, kGameAreaReqFacingOffset);
    write_at<u8>(ctx.scratchpad, kScratchByte1Offset, static_cast<u8>((facing >> 4) & 0x07u));
    write_at<u8>(ctx.game_area, kGameAreaReqFacingOffset, static_cast<u8>(facing & 0x8Fu));
    pick_entry_request_type(ctx.game_area, ctx.world_map_area_ids);
    select_entry_music(read_at<i16>(ctx.game_area, kGameAreaReqCellXOffset),
                       read_at<i16>(ctx.game_area, kGameAreaReqCellYOffset),
                       read_at<u16>(ctx.game_area, kGameAreaReqAreaIdOffset), ctx.game, ctx.game_area, ctx.save_data,
                       ctx.music_choices, ctx.find_zone, ctx.test_flag);
}

[[nodiscard]] inline i32 request_link_at_cell(i32 cell_x, i32 cell_y, const LinkRequestContext& ctx) {
    const auto* exits = read_at<const u8*>(ctx.area_load, kAreaLoadExitsOffset);
    const auto raw_last = read_at<u8>(ctx.area_load, kAreaLoadLastExitOffset);
    const i32 last_exit = (raw_last >= 0x80u) ? (static_cast<i32>(raw_last) - 256) : static_cast<i32>(raw_last);
    for (i32 n = last_exit; n >= 0; --n) {
        const u8* link = exits + static_cast<usize>(n) * kLocaleStride;
        if (link_matches_cell(link, cell_x, cell_y)) {
            apply_link_destination(link, ctx);
            return 0;
        }
    }
    return 1;
}

[[nodiscard]] inline i32 party_check_walk_step(u8* self, const u8* game, u8* scratchpad, const u8* route_speed_scale,
                                               const FacingOffset32* facing_offsets, I32Fn get_walk_type,
                                               HeightReadStepFn read_step, HeightReadFn read_height) {
    const u8 saved = read_at<u8>(self, kActorDirectionOffset);
    const i32 type = get_walk_type();
    const u8 base_timer = (saved == kFacingUpRight || saved == kFacingDownLeft) ? 32u : 16u;
    const u8* current = read_at<const u8*>(game, kGameCurrentOffset);
    const u8 rate = route_speed_scale[read_at<u8>(current, kPartyMemberFieldCounterOffset)];
    const u8 timer = static_cast<u8>(base_timer / rate);
    write_at<u8>(self, kActorTimerOffset, timer);
    const i32 scale = read_at<u8>(self, kActorVoiceFlagsRawOffset) == 0u ? 1 : 2;
    const i32 next_x = read_at<i32>(self, kActorPosXOffset) + facing_offsets[saved].x * rate * timer * scale;
    const i32 next_y = read_at<i32>(self, kActorPosYOffset) + facing_offsets[saved].y * rate * timer * scale;
    write_at<i32>(scratchpad, kScratchWord2Offset, next_x);
    write_at<i32>(scratchpad, kScratchWord3Offset, next_y);
    const i32 masked = type & 0xFF;
    if (masked == 0 || masked == 2 || masked == 4 || masked == 5) {
        return 1;
    }
    if (masked == 3) {
        const i32 res = read_step(next_x, next_y, saved);
        if (scratchpad[kScratchByte0Offset] != 0u) {
            if (static_cast<i16>(res) >= 0x41) {
                write_at<u8>(self, kActorDirectionOffset, saved);
                return 1;
            }
            read_height(next_x, next_y);
        }
        return 0;
    }
    if (masked == 6) {
        return 5;
    }
    return masked == 7 ? 6 : 0;
}

struct PartySpritesContext {
    u8* game;
    u8* save_data;
    const u8* emi_loaded_char;
    const u8* party_archive_members;
    const u8* char_footprint_flags;
    const u8* char_slot;
    const u8* area_draw_mode;
    const u8* sys_threads;
    PtrFn set_self;
    PtrFn free_fade_target;
    PaletteLoadFn palette_load;
    VoidFn battlers_reset;
    VoidFn set_field_flags_by_status;
    AllocFadeFn alloc_fade;
    HostPtrFn host_ptr;
};

inline void party_member_load_sprite(u8* self, i32 character_id, i32 party_slot, const PartySpritesContext& ctx) {
    const u8 key = static_cast<u8>(character_id & 0xFF);
    const u8* entry = ctx.party_archive_members + static_cast<usize>(*ctx.emi_loaded_char & 0x7Fu) * 3u;
    u8 index = 0u;
    while (index < 3u && entry[index] != key) {
        ++index;
    }
    ctx.free_fade_target(self);
    auto* sprites_base = static_cast<u8*>(ctx.host_ptr(kCharSpritesBaseAddr));
    const u32 section_off = read_at<u32>(sprites_base, static_cast<usize>(index) * 4u);
    write_at<u16>(self, kActorScriptSectionOffset, index);
    write_at<u8>(self, kActorActiveFlagsOffset, 1u);
    write_at<u8*>(self, kActorSpriteSectionOffset, sprites_base + section_off);
    const u8 slot = static_cast<u8>(party_slot & 0xFF);
    write_at<u8>(self, kActorClutSelectOffset, static_cast<u8>(slot + 0x78u));
    write_at<u8>(self, kActorPalette8BitOffset, kPaletteTypeCells2);
    write_at<u8>(self, kActorSheetPageOffset, 5u);
    write_at<u8>(self, kActorSheetRowOffset, static_cast<u8>(slot * 0x50u));
    const u8 footprint = ctx.char_footprint_flags[key];
    write_at<u8>(self, kActorRotationOffset, footprint);
    write_at<u8>(self, kActorDrawLayerOffset, *ctx.area_draw_mode);
    write_at<u32>(self, kActorVoiceFlagsRawOffset, footprint != 0u ? 1u : 0u);
    write_at<u32>(self, kActorTintFlagsOffset, 0u);
    auto* stage = static_cast<u8*>(ctx.host_ptr(kPaletteStageAddr));
    ctx.palette_load(stage + static_cast<usize>(slot) * 0x40u, 0);
}

inline void party_battlers_build(u32 order, const PartySpritesContext& ctx) {
    if (ctx.sys_threads[kThread0RequestOffset] != kGameRequestShop) {
        ctx.battlers_reset();
    }
    const u8 party_size = read_at<u8>(ctx.game, kGamePartySizeOffset);
    const u8* order_row = ctx.save_data + kSavePartyOrderOffset + static_cast<usize>(order & 0xFFu) * 3u;
    for (u8 i = 0u; i < party_size; ++i) {
        u8* battler = ctx.game + static_cast<usize>(i) * kPartyMemberStride;
        write_at<u8*>(ctx.game, kGameCurrentOffset, battler);
        ctx.set_self(battler);
        write_at<u8>(battler, kPartyMemberFlagsOffset, kPartyMemberOccupied);
        write_at<u8>(battler, kActorVarsOffset + 2u, i);
        const u8 char_id = order_row[i];
        party_member_load_sprite(battler, char_id, i, ctx);
        write_at<u8>(battler, kActorScaleFlagOffset, 0u);
        write_at<i32>(battler, kActorScaleXOffset, 65536);
        write_at<i32>(battler, kActorScaleYOffset, 65536);
        const u8 slot = ctx.char_slot[char_id];
        write_at<u8>(battler, kPartyMemberCharIndexOffset, slot);
        std::memcpy(battler + kPartyMemberChrOffset,
                    ctx.save_data + kSaveCharactersOffset + static_cast<usize>(slot) * kCharacterStride,
                    kCharacterStride);
        write_at<u8>(battler, kPartyMemberStatusFieldFlagsOffset,
                     static_cast<u8>(read_at<u8>(battler, kPartyMemberStatusFieldFlagsOffset) & 0xFEu));
        if ((order & 0xFFu) != 0u) {
            const u8 char_slot_idx =
                read_at<u8>(ctx.game + static_cast<usize>(i) * kPartyMemberStride, kPartyMemberCharIndexOffset);
            const u16 status = read_at<u16>(ctx.save_data, kSaveCharactersOffset +
                                                               static_cast<usize>(char_slot_idx) * kCharacterStride +
                                                               kCharacterStatusOffset);
            if ((status & kStatusPoisoned) != 0u) {
                (void)ctx.alloc_fade(battler, -4, -8, 0, 0);
            }
        } else {
            ctx.set_field_flags_by_status();
        }
    }
}

inline void party_load_palettes(const PartySpritesContext& ctx) {
    const u8 party_size = read_at<u8>(ctx.game, kGamePartySizeOffset);
    auto* stage = static_cast<u8*>(ctx.host_ptr(kPaletteStageAddr));
    for (u8 i = 0u; i < party_size; ++i) {
        u8* work = ctx.game + static_cast<usize>(i) * kPartyMemberStride;
        ctx.set_self(work);
        ctx.free_fade_target(work);
        ctx.palette_load(stage + static_cast<usize>(i) * 0x40u, 0);
    }
}

struct InnSceneContext {
    u8* save_data;
    u8* sys_threads;
    u8* area_draw_flags;
    i8* menu_font_param;
    u8* shop_screen_type;
    u8* menu_step;
    u8* shop_stock_param;
    VoidFn set_script_active;
    VoidFn clear_script_active;
    U8Fn ui_mode_set;
    VoidFn rebuild_party_stats;
    I32VoidFn bgm_pause;
    I32VoidFn bgm_resume;
    VoidFn xa_start_stream;
    I32Fn xa_is_idle;
    I32VoidFn message_start_area;
};

[[nodiscard]] inline bool window_effect_busy(const u8* sys_threads) noexcept {
    return read_at<u16>(sys_threads, kWindowEffectThreadStateOffset) != 0u;
}

inline void open_inn_save_menu(const InnSceneContext& ctx, i8 next_step) noexcept {
    *ctx.menu_font_param = -2;
    *ctx.shop_screen_type = 1u;
    write_at<u16>(ctx.sys_threads, kThread0StateOffset, kGameModeShop);
    *ctx.menu_step = 0u;
    *ctx.shop_stock_param = 0u;
    write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, next_step);
}

inline void scene_run_inn_rest(i8 step, const InnSceneContext& ctx) {
    if (step == 0 || step == 20) {
        ctx.set_script_active();
        ctx.ui_mode_set(kUiModeFadeOut);
        write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, static_cast<i8>(step + 1));
    } else if ((step == 1 || step == 21) && !window_effect_busy(ctx.sys_threads)) {
        *ctx.area_draw_flags = 0u;
        ctx.rebuild_party_stats();
        ctx.bgm_pause(read_at<u8>(ctx.save_data, kSaveBgmIdOffset));
        ctx.xa_start_stream();
        write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, static_cast<i8>(step + 1));
    } else if ((step == 2 || step == 22) && (ctx.xa_is_idle() & 0xFF) != 0) {
        ctx.bgm_resume(read_at<u8>(ctx.save_data, kSaveBgmIdOffset));
        ctx.ui_mode_set(kUiModeFadeIn);
        *ctx.area_draw_flags = kAreaDrawAllFlags;
        write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, static_cast<i8>(step + 1));
    } else if ((step == 3 || step == 23) && !window_effect_busy(ctx.sys_threads)) {
        if (step == 3) {
            write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 10);
        } else {
            open_inn_save_menu(ctx, 6);
        }
    }
}

inline void scene_run_inn(const InnSceneContext& ctx) {
    const i8 step = read_at<i8>(ctx.save_data, kSaveSceneEventStepOffset);
    if ((step >= 0 && step <= 3) || (step >= 20 && step <= 23)) {
        scene_run_inn_rest(step, ctx);
        return;
    }
    if (step == 5 && ctx.sys_threads[kThread0RequestOffset] != kGameRequestMessage) {
        ctx.set_script_active();
        write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 6);
    } else if (step == 6) {
        open_inn_save_menu(ctx, 7);
    } else if (step == 7 && read_at<u16>(ctx.sys_threads, kThread0StateOffset) == kGameModeField) {
        write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 10);
    } else if (step == 10) {
        const u8 sel = read_at<u8>(ctx.save_data, kSaveSceneEventSelectionOffset);
        if (sel != 0xFFu) {
            ctx.message_start_area(sel);
            ctx.sys_threads[kThread0RequestOffset] = kGameRequestMessage;
        }
        write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 11);
    } else if (step == 11 && ctx.sys_threads[kThread0RequestOffset] != kGameRequestMessage) {
        ctx.clear_script_active();
        write_at<u8>(ctx.save_data, kSaveSceneEventModeOffset, kSceneEventNone);
        write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 0);
        write_at<u8>(ctx.save_data, kSaveSceneEventSelectionOffset, 0u);
    }
}

inline void project_world_point(const i32* world_pos, const i16* screen_xy, i16* out_xy, RotTransFn rot_trans) {
    const i16 rot[4]{
        static_cast<i16>((world_pos[0] >> 9) - 0x4000),
        static_cast<i16>((world_pos[1] >> 9) - 0x4000),
        static_cast<i16>(-static_cast<i16>(static_cast<u32>(world_pos[2]) >> 16) / 2),
        0,
    };
    i32 projected[4]{};
    long flag = 0;
    rot_trans(rot, projected, &flag);
    if (projected[2] == 0) {
        out_xy[0] = 0;
        out_xy[1] = 0;
        return;
    }
    out_xy[0] = static_cast<i16>((screen_xy[0] * 1000) / projected[2]);
    out_xy[1] = static_cast<i16>((screen_xy[1] * 1000) / projected[2]);
}

} // namespace bof3::area_scene_ops
