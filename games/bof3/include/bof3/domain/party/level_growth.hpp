#pragma once

#include <bof3/domain/party/layout.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/types.hpp>

#include <cstring>

namespace bof3::domain::party {

inline constexpr i32 kHookFuncApplyLevelUps = 4;
inline constexpr i32 kHookCapHp = 4;
inline constexpr i32 kHookCapAp = 5;
inline constexpr i32 kHookCapStat = 6;
inline constexpr i32 kHookLevelStatGain = 19;

using HookCapFn = i64 (*)(const char* name, i64 default_cap);
using HookCapValueFn = i64 (*)(i32 id, i64 value);
using HookGainValueFn = i64 (*)(i32 id, i64 value, i32 char_id, i32 level, i32 stat_idx);
using HookFuncLevelUpFn = i32 (*)(i32 id, i32 char_id);
using GainStatFn = u16 (*)(u16 current, i32 gain, u32 cap);
using AddAbilityFn = void (*)(u8 ability_id, u8 char_id, u8 flag0, u8 flag1);
using RebuildStatsFn = void (*)(u8* character);

struct LevelUpOps {
    const void* default_growth = nullptr;
    HookFuncLevelUpFn hook_func = nullptr;
    state::TableBaseFn hook_table = nullptr;
    HookCapFn hook_cap = nullptr;
    HookCapValueFn hook_cap_value = nullptr;
    HookGainValueFn hook_gain = nullptr;
    GainStatFn gain_hp = nullptr;
    GainStatFn gain_ap = nullptr;
    GainStatFn gain_stat = nullptr;
    AddAbilityFn add_ability = nullptr;
    RebuildStatsFn rebuild_stats = nullptr;
    i64 default_stat_cap = 0;
};

[[nodiscard]] inline i32 level_growth_stat_value(const u8* row, i32 stat_idx) noexcept {
    switch (stat_idx) {
    case 0:
        return row[2];
    case 1:
        return row[3];
    case 2:
        return row[4] >> 4;
    case 3:
        return row[4] & 0x0F;
    case 4:
        return row[5] >> 4;
    default:
        return row[5] & 0x0F;
    }
}

inline void apply_single_level_up(u8* record, u8 cid, u8 level, usize row_off, const LevelUpOps& ops) {
    struct LevelStatSpec {
        const char* name = nullptr;
        i32 hook_id = 0;
    };
    static constexpr LevelStatSpec kLevelStats[] = {
        {"hp", kHookCapHp},     {"ap", kHookCapAp},     {"stat", kHookCapStat},
        {"stat", kHookCapStat}, {"stat", kHookCapStat}, {"stat", kHookCapStat},
    };
    for (i32 stat_idx = 0; stat_idx < 6; ++stat_idx) {
        const auto* table = static_cast<const u8*>(ops.hook_table("level_growth", ops.default_growth));
        const i32 growth = level_growth_stat_value(table + row_off, stat_idx);
        const i32 mod = state::sign_extend_u8(record[kCharLevelUpModifiersOffset + static_cast<usize>(stat_idx)]);
        const i64 hooked = ops.hook_gain(kHookLevelStatGain, static_cast<i64>(growth) + static_cast<i64>(mod),
                                         static_cast<i32>(cid), static_cast<i32>(level), stat_idx);
        const auto& spec = kLevelStats[static_cast<usize>(stat_idx)];
        const i64 cap_raw = ops.hook_cap(spec.name, ops.default_stat_cap);
        const i64 cap = ops.hook_cap_value(spec.hook_id, cap_raw);
        const i32 clamped = (hooked < 0) ? 0 : static_cast<i32>(hooked);
        const usize stat_off = kCharBaseOffset + (static_cast<usize>(stat_idx) * sizeof(u16));
        const u16 current_val = state::read_at<u16>(record, stat_off);
        GainStatFn gain_fn = ops.gain_stat;
        if (stat_idx == 0) {
            gain_fn = ops.gain_hp;
        } else if (stat_idx == 1) {
            gain_fn = ops.gain_ap;
        }
        state::write_at<u16>(record, stat_off, gain_fn(current_val, clamped, static_cast<u32>(cap)));
    }
    const auto* table_a = static_cast<const u8*>(ops.hook_table("level_growth", ops.default_growth));
    ops.add_ability(table_a[row_off + 6u], cid, 0u, 0u);
    const auto* table_b = static_cast<const u8*>(ops.hook_table("level_growth", ops.default_growth));
    ops.add_ability(table_b[row_off + 7u], cid, 0u, 0u);
}

// Applies all pending level-ups for char_id, preserving every hook call and order.
inline void apply_level_ups(i32 char_id, u8* save_data, const LevelUpOps& ops) {
    if (ops.hook_func(kHookFuncApplyLevelUps, char_id) != 0) return;
    const u8 cid = static_cast<u8>(char_id);
    u8* record = save_data + kSaveCharactersOffset + (static_cast<usize>(cid) * kCharacterStride);
    const usize growth_char_off = static_cast<usize>(cid) * kLevelGrowthCharStride;
    const i32 exp = static_cast<i32>(state::read_at<u32>(record, kCharExpOffset));

    i32 exp_sum = 0;
    u8 new_level = 1u;
    while (static_cast<i64>(new_level) < ops.hook_cap("level", static_cast<i64>(kLevelGrowthLevels))) {
        const auto* table = static_cast<const u8*>(ops.hook_table("level_growth", ops.default_growth));
        exp_sum += state::read_at<u16>(table, growth_char_off + (static_cast<usize>(new_level) * kLevelGrowthStride));
        if (exp < exp_sum) break;
        ++new_level;
    }

    const u8 current_level = record[kCharLevelOffset];
    if (static_cast<i64>(current_level) == ops.hook_cap("level", static_cast<i64>(kLevelGrowthLevels)) ||
        static_cast<i32>(new_level) - static_cast<i32>(current_level) <= 0) {
        return;
    }

    for (u8 level = current_level; level < new_level; ++level) {
        apply_single_level_up(record, cid, level, growth_char_off + (static_cast<usize>(level) * kLevelGrowthStride),
                              ops);
    }
    record[kCharLevelOffset] = new_level;
    ops.rebuild_stats(record);
}

// Rebuilds stats and restores HP/AP/willpower for all recruited characters, then copies active party rows.
inline void rebuild_party_stats(u8* save_data, u8* game, const u8* char_slots, RebuildStatsFn rebuild_stats) {
    for (usize i = 0; i < kCharSlotCount; ++i) {
        u8* record = save_data + kSaveCharactersOffset + (i * kCharacterStride);
        if ((record[kCharPartyFlagsOffset] & 0x01u) != 0u) {
            record[kCharFatigueOffset] = 0u;
            rebuild_stats(record);
            std::memset(record + kCharStatusOffset, 0, sizeof(u32));
            record[kCharWillpowerOffset] = record[kCharStatsWillpowerOffset];
            state::write_at<u16>(record, kCharCurrentHpOffset, state::read_at<u16>(record, kCharStatsMaxHpOffset));
            state::write_at<u16>(record, kCharApOffset, state::read_at<u16>(record, kCharStatsMaxApOffset));
        }
    }
    const auto party_count = static_cast<usize>(game[kGamePartySizeOffset]);
    for (usize i = 0; i < party_count; ++i) {
        const u8 slot = char_slots[save_data[kSaveFieldOrderOffset + i]];
        const u8* src = save_data + kSaveCharactersOffset + (static_cast<usize>(slot) * kCharacterStride);
        u8* dst = game + kMemberCharOffset + (i * kPartyMemberStride);
        std::memcpy(dst, src, kCharacterStride);
    }
}

// Zeroes the 3x3 battle ability cursor table in save data.
inline void clear_battle_ability_cursors(u8* save_data) noexcept {
    std::memset(save_data + kSaveAbilityCursorsOffset, 0, 9u);
}

} // namespace bof3::domain::party
