#pragma once

#include <bof3/types.hpp>

#include <array>
#include <cstring>
#include <utility>

namespace bof3::world_data_ops {

// Verified LP64 offsets for Character (size 0xA4).
inline constexpr usize kCharStride = 0xA4u;
inline constexpr usize kCharEquipWeaponOffset = 0x0Eu;
inline constexpr usize kCharEquipShieldOffset = 0x0Fu;
inline constexpr usize kCharEquipHelmetOffset = 0x10u;
inline constexpr usize kCharEquipArmorOffset = 0x11u;
inline constexpr usize kCharEquipAcc0Offset = 0x12u;
inline constexpr usize kCharEquipAcc1Offset = 0x13u;
inline constexpr usize kCharHpOffset = 0x14u;
inline constexpr usize kCharInoculationsOffset = 0x19u;
inline constexpr usize kCharFatigueOffset = 0x1Au;
inline constexpr usize kCharMasterIdOffset = 0x1Bu;
inline constexpr usize kCharStatsOffset = 0x1Cu;
inline constexpr usize kCharBaseOffset = 0x3Cu;
inline constexpr usize kCharStatsSize = 0x20u;
inline constexpr usize kStatsMaxHpOffset = 0x00u;
inline constexpr usize kStatsPowerOffset = 0x04u;
inline constexpr usize kStatsDefenseOffset = 0x06u;
inline constexpr usize kStatsAgilityOffset = 0x08u;
inline constexpr usize kStatsIntelligenceOffset = 0x0Au;
inline constexpr usize kStatsResistancesOffset = 0x0Fu;
inline constexpr usize kStatsSurpriseOffset = 0x18u;
inline constexpr usize kStatsReprisalOffset = 0x19u;
inline constexpr usize kStatsCriticalOffset = 0x1Au;
inline constexpr usize kStatsEvasionOffset = 0x1Bu;
inline constexpr usize kStatsAccuracyOffset = 0x1Cu;

inline constexpr u8 kGameNone = 0xFFu;
inline constexpr u8 kMasterModEnd = 0x0Eu;
inline constexpr u8 kCharIndexCount = 8u;
inline constexpr u8 kEquipPreviewHigher = 3u;
inline constexpr u8 kEquipPreviewLower = 2u;

// Verified LP64 offsets for SaveData (size 0x10B0).
inline constexpr usize kSaveCharactersOffset = 0x90u;
inline constexpr usize kSaveSceneEventFlagsOffset = 0x650u;
inline constexpr usize kSaveMasterBattleStreakOffset = 0xC1Bu;
inline constexpr usize kSaveFairyCounterOffset = 0xCD0u;
inline constexpr usize kSaveEmptyRoomCount1Offset = 0xCE0u;
inline constexpr usize kSaveEmptyRoomCount0Offset = 0xCE4u;
inline constexpr usize kSaveFairyJobProgressOffset = 0xCEBu;
inline constexpr usize kSaveFairyCultureOffset = 0xCECu;
inline constexpr usize kSaveFairyJobSumOffset = 0xCEDu;
inline constexpr usize kSaveFairyJobBonusOffset = 0xCEEu;
inline constexpr usize kSaveFairyJobsOffset = 0xCF0u;
inline constexpr usize kSaveFairyRoomsOffset = 0xED0u;
inline constexpr usize kSaveFairyRoomLevelsOffset = 0xED3u;
inline constexpr usize kSaveFairyRoomTimersOffset = 0xED4u;
inline constexpr usize kFairyJobCount = 60u;
inline constexpr usize kFairyJobStride = 8u;
inline constexpr usize kFairyRoomCount = 8u;
inline constexpr usize kFairyRoomStride = 8u;
inline constexpr u8 kScenarioAdultDauna = 8u;
inline constexpr u8 kFairyCultureEventFlag = 245u;
inline constexpr u8 kFairyFirstBuildFlag = 246u;

inline constexpr u16 kAreaIdDesertMap = 0xBDu;
inline constexpr i32 kCameraBaseDepth = 0x1194;
inline constexpr i32 kCameraScrollTileWrap = 0x200;

template <typename T> inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(static_cast<void*>(&value), static_cast<const void*>(base + offset), sizeof(T));
    return value;
}

template <typename T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(static_cast<void*>(base + offset), static_cast<const void*>(&value), sizeof(T));
}

inline void apply_master_modifier(u8* stats, u8 op, u8 raw_val, void (*add_res)(u8*, i8), void (*add_pct)(u8*, u8)) {
    if (op <= 8u) {
        add_res(stats + kStatsResistancesOffset + op, static_cast<i8>(raw_val));
    } else if (op >= 9u && op <= 13u) {
        add_pct(stats + kStatsSurpriseOffset + (op - 9u), raw_val);
    }
}

inline void char_apply_master(u8* character, u8* const* master_mods, void (*add_res)(u8*, i8),
                              void (*add_pct)(u8*, u8)) {
    const u8 master_id = character[kCharMasterIdOffset];
    if (master_id == kGameNone) {
        return;
    }
    const u8* pc = master_mods[master_id];
    if (pc == nullptr) {
        return;
    }
    while (*pc != kMasterModEnd) {
        apply_master_modifier(character + kCharStatsOffset, *pc, pc[1], add_res, add_pct);
        pc += 2;
    }
}

struct RebuildStatsContext {
    u8* save_characters = nullptr;
    u8* const* master_mods = nullptr;
    const u8* char_stat_bonuses = nullptr;
    void (*apply_weapon)(u8* character) = nullptr;
    void (*apply_armor)(u8* character) = nullptr;
    void (*apply_accessories)(u8* character) = nullptr;
    void (*add_res)(u8* slot, i8 delta) = nullptr;
    void (*add_pct)(u8* slot, u8 delta) = nullptr;
};

inline void char_rebuild_stats(const RebuildStatsContext& ctx, u8* character) {
    std::memcpy(character + kCharStatsOffset, character + kCharBaseOffset, kCharStatsSize);
    ctx.apply_weapon(character);
    ctx.apply_armor(character);
    ctx.apply_accessories(character);
    char_apply_master(character, ctx.master_mods, ctx.add_res, ctx.add_pct);

    const auto base_hp = static_cast<i32>(read_at<u16>(character + kCharBaseOffset, kStatsMaxHpOffset));
    const auto fatigue = static_cast<i32>(character[kCharFatigueOffset]);
    const auto loss = (base_hp * fatigue + 5) / 10;
    const auto next_hp = static_cast<u16>(read_at<u16>(character + kCharStatsOffset, kStatsMaxHpOffset) - loss);
    write_at<u16>(character + kCharStatsOffset, kStatsMaxHpOffset, next_hp);
    if (next_hp < read_at<u16>(character, kCharHpOffset)) {
        write_at<u16>(character, kCharHpOffset, next_hp);
    }

    static constexpr std::array<u8, 8> kInoculationResIndex{0u, 1u, 2u, 3u, 4u, 6u, 7u, 8u};
    const u8 inoc = character[kCharInoculationsOffset];
    for (usize bit = 0; bit < kInoculationResIndex.size(); ++bit) {
        if ((inoc & (1u << bit)) != 0u) {
            ctx.add_res(character + kCharStatsOffset + kStatsResistancesOffset + kInoculationResIndex[bit], 2);
        }
    }

    for (u8 idx = 0; idx < kCharIndexCount; ++idx) {
        if (character != ctx.save_characters + static_cast<usize>(idx) * kCharStride) {
            continue;
        }
        const u8* bonus = ctx.char_stat_bonuses + static_cast<usize>(idx) * 5u;
        for (usize s = 0; s < 5u; ++s) {
            u8* const slot = character + kCharStatsOffset + kStatsSurpriseOffset + s;
            if (*slot != 0u) {
                ctx.add_pct(slot, bonus[s]);
            }
        }
    }
}

inline void char_preview_equip(const RebuildStatsContext& ctx, u8 char_id, u8 slot, u8 item_id, u8* flags,
                               u16* values) {
    u8* const live = ctx.save_characters + static_cast<usize>(char_id) * kCharStride;
    std::array<u8, kCharStride> preview{};
    std::memcpy(preview.data(), live, kCharStride);
    if (slot <= 5u) {
        preview[kCharEquipWeaponOffset + slot] = item_id;
    }
    char_rebuild_stats(ctx, preview.data());
    static constexpr std::array<usize, 4> kStatOffs{
        kCharStatsOffset + kStatsPowerOffset,
        kCharStatsOffset + kStatsDefenseOffset,
        kCharStatsOffset + kStatsIntelligenceOffset,
        kCharStatsOffset + kStatsAgilityOffset,
    };
    for (usize i = 0; i < kStatOffs.size(); ++i) {
        const auto before = read_at<u16>(live, kStatOffs[i]);
        const auto after = read_at<u16>(preview.data(), kStatOffs[i]);
        values[i] = after;
        if (before < after) {
            flags[i] = kEquipPreviewHigher;
        } else if (before > after) {
            flags[i] = kEquipPreviewLower;
        } else {
            flags[i] = 0u;
        }
    }
}

struct FairyProgressContext {
    u8* save_data = nullptr;
    u8 scenario_id = 0u;
    const u8* masters_met = nullptr;
    const u8* construction_thresholds = nullptr;
    i32 (*test_flag)(const u8* flags, i32 bit) = nullptr;
    void (*set_flag)(u8* flags, i32 bit) = nullptr;
};

inline i32 count_fairy_jobs_for_room(const u8* jobs, i32 room_id) noexcept {
    i32 total = 0;
    for (usize i = 0; i < kFairyJobCount; ++i) {
        const u8* entry = jobs + i * kFairyJobStride;
        if (entry[0] != 0u && static_cast<i32>(entry[1]) == room_id) {
            ++total;
        }
    }
    return total;
}

inline void count_empty_fairy_rooms(u8* save_data, u8 key, usize counter_offset) noexcept {
    const u8* rooms = save_data + kSaveFairyRoomsOffset;
    const u8* jobs = save_data + kSaveFairyJobsOffset;
    i32 total = 0;
    for (usize room = 0; room < kFairyRoomCount; ++room) {
        const u8* rec = rooms + room * kFairyRoomStride;
        if (rec[0] == 4u && rec[1] == key) {
            total += count_fairy_jobs_for_room(jobs, static_cast<i32>(room + 1u));
        }
    }
    if ((total & 0xFF) == 0) {
        write_at<i32>(save_data, counter_offset, read_at<i32>(save_data, counter_offset) + 1);
    }
}

inline void tick_empty_fairy_room_timers(u8* save_data, u8 key) noexcept {
    const u8* rooms = save_data + kSaveFairyRoomsOffset;
    const u8* levels = save_data + kSaveFairyRoomLevelsOffset;
    const u8* jobs = save_data + kSaveFairyJobsOffset;
    for (usize room = 0; room < kFairyRoomCount; ++room) {
        const usize step = room * kFairyRoomStride;
        if (rooms[step] != key || levels[step] == 0u) {
            continue;
        }
        if ((count_fairy_jobs_for_room(jobs, static_cast<i32>(room + 1u)) & 0xFF) == 0) {
            const usize timer_off = kSaveFairyRoomTimersOffset + step;
            write_at<i32>(save_data, timer_off, read_at<i32>(save_data, timer_off) + 1);
        }
    }
}

inline void advance_fairy_construction(const FairyProgressContext& ctx) {
    u8* const save = ctx.save_data;
    const u8* jobs = save + kSaveFairyJobsOffset;
    u8* const event_flags = save + kSaveSceneEventFlagsOffset;
    for (i32 bit = kFairyFirstBuildFlag; bit < 256; ++bit) {
        if (ctx.test_flag(event_flags, bit) != 0) {
            continue;
        }
        const bool primary = (bit == 246 || bit == 249 || bit == 252);
        const i32 count = count_fairy_jobs_for_room(jobs, primary ? 10 : 11);
        if ((count & 0xFF) != 0) {
            const u32 next = read_at<u32>(save, kSaveFairyCounterOffset) + 1u;
            write_at<u32>(save, kSaveFairyCounterOffset, next);
            const u8 raw_base = ctx.construction_thresholds[bit - kFairyFirstBuildFlag];
            const i32 base = (raw_base >= 0x80u) ? (static_cast<i32>(raw_base) - 256) : static_cast<i32>(raw_base);
            const i32 sub = primary ? save[kSaveFairyJobSumOffset] : save[kSaveFairyJobBonusOffset];
            const i32 thresh = (base - sub < 5) ? 5 : (base - sub);
            if (std::cmp_greater_equal(next, thresh)) {
                ctx.set_flag(event_flags, bit);
                write_at<u32>(save, kSaveFairyCounterOffset, 0u);
            }
        }
        break;
    }
}

inline void update_post_battle_progress(const FairyProgressContext& ctx) {
    u8* const save = ctx.save_data;
    if (ctx.test_flag(ctx.masters_met, 4) != 0 && ctx.test_flag(ctx.masters_met + 3, 4) == 0 &&
        save[kSaveMasterBattleStreakOffset] < 30u) {
        save[kSaveMasterBattleStreakOffset] = static_cast<u8>(save[kSaveMasterBattleStreakOffset] + 1u);
    }
    if (ctx.scenario_id >= kScenarioAdultDauna && save[kSaveFairyJobProgressOffset] != 0u) {
        advance_fairy_construction(ctx);
        if (save[kSaveFairyCultureOffset] < 7u) {
            count_empty_fairy_rooms(save, 1u, kSaveEmptyRoomCount1Offset);
        }
        if (save[kSaveFairyJobProgressOffset] < 10u) {
            count_empty_fairy_rooms(save, 0u, kSaveEmptyRoomCount0Offset);
        }
        tick_empty_fairy_room_timers(save, 5u);
        tick_empty_fairy_room_timers(save, 11u);
    }
    u8* const event_flags = save + kSaveSceneEventFlagsOffset;
    if (ctx.test_flag(event_flags, kFairyCultureEventFlag) == 0 && save[kSaveFairyCultureOffset] >= 4u) {
        ctx.set_flag(event_flags, kFairyCultureEventFlag);
    }
}

inline u8 direction_from_delta(i32 dx, i32 dy, u8 fallback) noexcept {
    if (dx < 0 && dy < 0) return 0u;
    if (dx > 0 && dy > 0) return 4u;
    if (dx < 0 && dy > 0) return 6u;
    if (dx > 0 && dy < 0) return 2u;
    if (dx > 0) return 3u;
    if (dx < 0) return 7u;
    if (dy > 0) return 5u;
    if (dy < 0) return 1u;
    return fallback;
}

struct ExeLoadOps {
    u8* sector_buffer = nullptr;
    u8* exe_header = nullptr;
    usize exe_header_size = 0u;
    i32 (*search_file)(void* file, const char* path) = nullptr;
    void (*set_loc)(const void* file) = nullptr;
    void (*set_loc_next)(void* file) = nullptr;
    void (*read_cd)(i32 sectors, void* dst, i32 mode) = nullptr;
    i32 (*read_sync)() = nullptr;
    void (*vsync)() = nullptr;
    u32 (*exe_size)(const u8* header) = nullptr;
    void* (*exe_load_addr)(const u8* header) = nullptr;
};

inline i32 wait_read_cd(const ExeLoadOps& ops, i32 size, void* buffer, i32 mode) {
    const i32 rounded = (size + 0x7FF < 0) ? (size + 0xFFE) : (size + 0x7FF);
    ops.read_cd(rounded >> 11, buffer, mode);
    for (;;) {
        const i32 status = ops.read_sync();
        if (status <= 0) {
            return status;
        }
        ops.vsync();
    }
}

inline i32 load_exe(const ExeLoadOps& ops, const char* path) {
    std::array<u8, 32> file{};
    constexpr i32 kCdMode = 0x80;
    constexpr i32 kSectorBytes = 0x800;
    for (i32 attempt = 0; attempt < 10; ++attempt) {
        if (ops.search_file(file.data(), path) != 0) {
            ops.set_loc(file.data());
            if (wait_read_cd(ops, kSectorBytes, ops.sector_buffer, kCdMode) == 0) {
                std::memcpy(ops.exe_header, ops.sector_buffer, ops.exe_header_size);
                ops.set_loc_next(file.data());
                if (wait_read_cd(ops, static_cast<i32>(ops.exe_size(ops.exe_header)), ops.exe_load_addr(ops.exe_header),
                                 kCdMode) == 0) {
                    return 0;
                }
            }
        }
    }
    return -1;
}

struct CameraUpdateContext {
    u16 area_id = 0u;
    i32* cam_x = nullptr;
    i32* cam_y = nullptr;
    i32* cam_height = nullptr;
    i16* cam_speed = nullptr;
    i16* cam_height_delta = nullptr;
    u8* cam_moving = nullptr;
    i16* rem_x = nullptr;
    i16* rem_y = nullptr;
    u8* refresh_count = nullptr;
    i32 target_x = 0;
    i32 target_y = 0;
    i16 bundle_scroll = 0;
    void (*reset_hook)() = nullptr;
    void (*update_desert)() = nullptr;
    void (*load_col_next)() = nullptr;
    void (*load_col_prev)() = nullptr;
    void (*load_rows_next)() = nullptr;
    void (*load_rows_prev)() = nullptr;
    void (*cell_index)() = nullptr;
    void (*apply_camera_matrix)() = nullptr;
    void (*draw_ring)() = nullptr;
};

inline bool step_camera_remainders(const CameraUpdateContext& ctx) {
    bool refilled = false;
    if (*ctx.rem_x >= kCameraScrollTileWrap) {
        ctx.load_col_next();
        *ctx.rem_x = static_cast<i16>(*ctx.rem_x - kCameraScrollTileWrap);
        refilled = true;
    }
    if (*ctx.rem_x < -(kCameraScrollTileWrap - 1)) {
        ctx.load_col_prev();
        *ctx.rem_x = static_cast<i16>(*ctx.rem_x + kCameraScrollTileWrap);
        refilled = true;
    }
    if (*ctx.rem_y >= kCameraScrollTileWrap) {
        ctx.load_rows_next();
        *ctx.rem_y = static_cast<i16>(*ctx.rem_y - kCameraScrollTileWrap);
        refilled = true;
    }
    if (*ctx.rem_y < -(kCameraScrollTileWrap - 1)) {
        ctx.load_rows_prev();
        *ctx.rem_y = static_cast<i16>(*ctx.rem_y + kCameraScrollTileWrap);
        refilled = true;
    }
    if (refilled) {
        *ctx.refresh_count = 2;
        ctx.cell_index();
    }
    return refilled;
}

inline void update_camera(const CameraUpdateContext& ctx) {
    if (ctx.area_id == kAreaIdDesertMap) {
        ctx.reset_hook();
        ctx.update_desert();
        return;
    }
    const i32 dist_x = 0x800000 - ((*ctx.cam_x + 1) << 8) - (ctx.target_x & ~0x7FFF);
    if (dist_x != 0) {
        *ctx.cam_moving = 1u;
        const i32 step_x = ((dist_x > 0) ? 1 : -1) * *ctx.cam_speed;
        *ctx.cam_x += step_x;
        *ctx.rem_x = static_cast<i16>(*ctx.rem_x - step_x);
        *ctx.rem_y = static_cast<i16>(*ctx.rem_y - step_x);
    }
    const i32 dist_y = 0x800000 - (*ctx.cam_y << 8) - (ctx.target_y & ~0x7FFF);
    if (dist_y != 0) {
        *ctx.cam_moving = 1u;
        const i32 step_y = ((dist_y > 0) ? 1 : -1) * *ctx.cam_speed;
        *ctx.cam_y += step_y;
        *ctx.rem_x = static_cast<i16>(*ctx.rem_x + step_y);
        *ctx.rem_y = static_cast<i16>(*ctx.rem_y - step_y);
    }
    if (*ctx.cam_moving != 0u) {
        *ctx.cam_height += *ctx.cam_height_delta;
        if (ctx.bundle_scroll == 0) {
            *ctx.rem_y = static_cast<i16>(*ctx.rem_y - *ctx.cam_height_delta * 2);
        }
        *ctx.refresh_count = 2;
        const i32 rx = 0x800000 - ((*ctx.cam_x + 1) << 8) - (ctx.target_x & ~0x7FFF);
        const i32 ry = 0x800000 - (*ctx.cam_y << 8) - (ctx.target_y & ~0x7FFF);
        if ((rx | ry) == 0) {
            *ctx.cam_moving = 0u;
        }
    }
    step_camera_remainders(ctx);
    ctx.apply_camera_matrix();
    if (*ctx.refresh_count != 0u) {
        ctx.draw_ring();
        *ctx.refresh_count = static_cast<u8>(*ctx.refresh_count - 1u);
    }
}

} // namespace bof3::world_data_ops
