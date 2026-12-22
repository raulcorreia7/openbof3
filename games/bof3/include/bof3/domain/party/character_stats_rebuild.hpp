#pragma once

#include <bof3/domain/party/layout.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/types.hpp>

#include <array>
#include <cstring>

namespace bof3::domain::party {

// Distinct offset used by Char_RebuildStats (0x14u) in world_data_ops.hpp.
inline constexpr usize kCharRebuildHpFieldOffset = 0x14u;
inline constexpr u8 kGameNone = 0xFFu;
inline constexpr u8 kMasterModEnd = 0x0Eu;
inline constexpr u8 kCharIndexCount = 8u;
inline constexpr u8 kEquipPreviewHigher = 3u;
inline constexpr u8 kEquipPreviewLower = 2u;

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

inline void apply_char_stat_bonuses(const RebuildStatsContext& ctx, u8* character) {
    for (u8 idx = 0; idx < kCharIndexCount; ++idx) {
        if (character != ctx.save_characters + static_cast<usize>(idx) * kCharacterStride) {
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

inline void char_rebuild_stats(const RebuildStatsContext& ctx, u8* character) {
    std::memcpy(character + kCharStatsOffset, character + kCharBaseOffset, kCharStatsSize);
    ctx.apply_weapon(character);
    ctx.apply_armor(character);
    ctx.apply_accessories(character);
    char_apply_master(character, ctx.master_mods, ctx.add_res, ctx.add_pct);

    const auto base_hp = static_cast<i32>(state::read_at<u16>(character + kCharBaseOffset, kStatsMaxHpOffset));
    const auto fatigue = static_cast<i32>(character[kCharFatigueOffset]);
    const auto loss = (base_hp * fatigue + 5) / 10;
    const auto next_hp = static_cast<u16>(state::read_at<u16>(character + kCharStatsOffset, kStatsMaxHpOffset) - loss);
    state::write_at<u16>(character + kCharStatsOffset, kStatsMaxHpOffset, next_hp);
    if (next_hp < state::read_at<u16>(character, kCharRebuildHpFieldOffset)) {
        state::write_at<u16>(character, kCharRebuildHpFieldOffset, next_hp);
    }

    static constexpr std::array<u8, 8> kInoculationResIndex{0u, 1u, 2u, 3u, 4u, 6u, 7u, 8u};
    const u8 inoc = character[kCharInoculationsOffset];
    for (usize bit = 0; bit < kInoculationResIndex.size(); ++bit) {
        if ((inoc & (1u << bit)) != 0u) {
            ctx.add_res(character + kCharStatsOffset + kStatsResistancesOffset + kInoculationResIndex[bit], 2);
        }
    }

    apply_char_stat_bonuses(ctx, character);
}

inline void char_preview_equip(const RebuildStatsContext& ctx, u8 char_id, u8 slot, u8 item_id, u8* flags,
                               u16* values) {
    u8* const live = ctx.save_characters + static_cast<usize>(char_id) * kCharacterStride;
    std::array<u8, kCharacterStride> preview{};
    std::memcpy(preview.data(), live, kCharacterStride);
    if (slot <= 5u) {
        preview[kCharWeaponOffset + slot] = item_id;
    }
    char_rebuild_stats(ctx, preview.data());
    static constexpr std::array<usize, 4> kStatOffs{
        kCharStatsOffset + kStatsPowerOffset,
        kCharStatsOffset + kStatsDefenseOffset,
        kCharStatsOffset + kStatsIntelligenceOffset,
        kCharStatsOffset + kStatsAgilityOffset,
    };
    for (usize i = 0; i < kStatOffs.size(); ++i) {
        const auto before = state::read_at<u16>(live, kStatOffs[i]);
        const auto after = state::read_at<u16>(preview.data(), kStatOffs[i]);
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

} // namespace bof3::domain::party
