#pragma once

#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/types.hpp>

#include <utility>

namespace bof3::domain::battle {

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

struct FairyProgressContext {
    u8* save_data = nullptr;
    u8 scenario_id = 0u;
    const u8* masters_met = nullptr;
    const u8* construction_thresholds = nullptr;
    i32 (*test_flag)(const u8* flags, i32 bit) = nullptr;
    void (*set_flag)(u8* flags, i32 bit) = nullptr;
};

[[nodiscard]] inline i32 count_fairy_jobs_for_room(const u8* jobs, i32 room_id) noexcept {
    i32 total = 0;
    for (usize i = 0; i < kFairyJobCount; ++i) {
        const u8* entry = jobs + i * kFairyJobStride;
        if (entry[0] != 0u && std::cmp_equal(entry[1], room_id)) {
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
        state::write_at<i32>(save_data, counter_offset, state::read_at<i32>(save_data, counter_offset) + 1);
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
            state::write_at<i32>(save_data, timer_off, state::read_at<i32>(save_data, timer_off) + 1);
        }
    }
}

inline void advance_fairy_construction(const FairyProgressContext& ctx) {
    u8* const save = ctx.save_data;
    const u8* jobs = save + kSaveFairyJobsOffset;
    u8* const event_flags = save + state::kSaveSceneEventFlagsOffset;
    for (i32 bit = kFairyFirstBuildFlag; bit < 256; ++bit) {
        if (ctx.test_flag(event_flags, bit) != 0) {
            continue;
        }
        const bool primary = (bit == 246 || bit == 249 || bit == 252);
        const i32 count = count_fairy_jobs_for_room(jobs, primary ? 10 : 11);
        if ((count & 0xFF) != 0) {
            const u32 next = state::read_at<u32>(save, kSaveFairyCounterOffset) + 1u;
            state::write_at<u32>(save, kSaveFairyCounterOffset, next);
            const i32 base = state::sign_extend_u8(ctx.construction_thresholds[bit - kFairyFirstBuildFlag]);
            const i32 sub = primary ? save[kSaveFairyJobSumOffset] : save[kSaveFairyJobBonusOffset];
            const i32 thresh = (base - sub < 5) ? 5 : (base - sub);
            if (std::cmp_greater_equal(next, thresh)) {
                ctx.set_flag(event_flags, bit);
                state::write_at<u32>(save, kSaveFairyCounterOffset, 0u);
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
    u8* const event_flags = save + state::kSaveSceneEventFlagsOffset;
    if (ctx.test_flag(event_flags, kFairyCultureEventFlag) == 0 && save[kSaveFairyCultureOffset] >= 4u) {
        ctx.set_flag(event_flags, kFairyCultureEventFlag);
    }
}

} // namespace bof3::domain::battle
