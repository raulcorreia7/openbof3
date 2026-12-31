#include <bof3/sim/party/save_projection.hpp>

#include <algorithm>
#include <cstring>

namespace bof3::sim_party {
namespace {

constexpr usize kOffScriptVars = 0x020u;
constexpr usize kOffAreaId = 0x024u;
constexpr usize kOffEntryFacing = 0x027u;
constexpr usize kOffEntryX = 0x028u;
constexpr usize kOffEntryY = 0x02Cu;
constexpr usize kOffWindowStyle = 0x07Au;
constexpr usize kOffWindowClut = 0x07Bu;
constexpr usize kOffCharacters = 0x090u;
constexpr usize kCharRecordStride = 0xA4u;
constexpr usize kOffEventFlags = 0x650u;
constexpr usize kOffZenny = 0x678u;
constexpr usize kOffParty = 0x680u;
constexpr usize kOffLearnedAbilities = 0x6A8u;
constexpr usize kOffPlayClock = 0x6E8u;
constexpr usize kOffEmiLoadedChar = 0x74Cu;
constexpr usize kOffGameFlags = 0x74Du;
constexpr usize kOffBattleCount = 0x754u;
constexpr usize kOffTotalZenny = 0x758u;
constexpr usize kOffChestsOpened = 0x75Cu;
constexpr usize kOffSearchSpots = 0x760u;
constexpr usize kOffFishingSessions = 0x764u;
constexpr usize kOffInventoryIds = 0x774u;
constexpr usize kOffInventoryCounts = 0x974u;
constexpr usize kOffVitalItems = 0xB74u;
constexpr usize kOffAbilityStock = 0xB94u;
constexpr usize kOffMasterStreak = 0xC1Bu;
constexpr usize kOffGeneCombos = 0xC40u;
constexpr usize kOffFoundGenes = 0xC70u;
constexpr usize kOffMastersMet = 0xC74u;
constexpr usize kOffMastersApprenticed = 0xC77u;
constexpr usize kOffSummary = 0xCA0u;
constexpr usize kSidecarTailOffset = kRetailSaveFileSize; // 0x12B0

void WriteLe16(u8* p, u16 v) noexcept {
    p[0u] = static_cast<u8>(v & 0xFFu);
    p[1u] = static_cast<u8>((v >> 8u) & 0xFFu);
}

void WriteLe32(u8* p, u32 v) noexcept {
    p[0u] = static_cast<u8>(v & 0xFFu);
    p[1u] = static_cast<u8>((v >> 8u) & 0xFFu);
    p[2u] = static_cast<u8>((v >> 16u) & 0xFFu);
    p[3u] = static_cast<u8>((v >> 24u) & 0xFFu);
}

[[nodiscard]] u16 ReadLe16(const u8* p) noexcept {
    return static_cast<u16>(static_cast<u16>(p[0u]) | (static_cast<u16>(p[1u]) << 8u));
}

[[nodiscard]] u32 ReadLe32(const u8* p) noexcept {
    return static_cast<u32>(p[0u]) | (static_cast<u32>(p[1u]) << 8u) | (static_cast<u32>(p[2u]) << 16u) |
           (static_cast<u32>(p[3u]) << 24u);
}

void AppendU32(std::vector<u8>& out, u32 v) {
    u8 buf[4u]{};
    WriteLe32(buf, v);
    out.insert(out.end(), buf, buf + 4u);
}

void AppendI64(std::vector<u8>& out, i64 v) {
    const auto uv = static_cast<u64>(v);
    AppendU32(out, static_cast<u32>(uv & 0xFFFFFFFFu));
    AppendU32(out, static_cast<u32>((uv >> 32u) & 0xFFFFFFFFu));
}

[[nodiscard]] bool ConsumeU32(Span<const u8> data, usize& pos, u32& out) noexcept {
    if (pos + 4u > data.size()) return false;
    out = ReadLe32(data.data() + pos);
    pos += 4u;
    return true;
}

[[nodiscard]] bool ConsumeI64(Span<const u8> data, usize& pos, i64& out) noexcept {
    u32 lo = 0u;
    u32 hi = 0u;
    if (!ConsumeU32(data, pos, lo) || !ConsumeU32(data, pos, hi)) return false;
    out = static_cast<i64>((static_cast<u64>(hi) << 32u) | static_cast<u64>(lo));
    return true;
}

[[nodiscard]] u16 ClampU16(i64 v) noexcept {
    return static_cast<u16>(std::clamp<i64>(v, 0, 0xFFFF));
}

[[nodiscard]] u32 ClampU32(i64 v) noexcept {
    return static_cast<u32>(std::clamp<i64>(v, 0, 0xFFFFFFFF));
}

[[nodiscard]] u8 ClampU8(i64 v) noexcept {
    return static_cast<u8>(std::clamp<i64>(v, 0, 0xFF));
}

void WriteStatsBlock(u8* dst, const CharacterStatsBlock& s) noexcept {
    WriteLe16(dst + 0x00u, ClampU16(s.max_hp));
    WriteLe16(dst + 0x02u, ClampU16(s.max_ap));
    WriteLe16(dst + 0x04u, ClampU16(s.power));
    WriteLe16(dst + 0x06u, ClampU16(s.defense));
    WriteLe16(dst + 0x08u, ClampU16(s.agility));
    WriteLe16(dst + 0x0Au, ClampU16(s.intelligence));
    WriteLe16(dst + 0x0Cu, ClampU16(s.extra_stat));
    dst[0x0Eu] = s.willpower;
    for (usize r = 0u; r < sim_rules::kResistanceSlotCount; ++r) dst[0x0Fu + r] = s.resistances[r];
    dst[0x18u] = s.surprise_chance;
    dst[0x19u] = s.reprisal_chance;
    dst[0x1Au] = s.critical_chance;
    dst[0x1Bu] = s.evasion;
    dst[0x1Cu] = s.accuracy;
}

void ReadStatsBlock(const u8* src, CharacterStatsBlock& s) noexcept {
    s.max_hp = static_cast<i64>(ReadLe16(src + 0x00u));
    s.max_ap = static_cast<i64>(ReadLe16(src + 0x02u));
    s.power = static_cast<i64>(ReadLe16(src + 0x04u));
    s.defense = static_cast<i64>(ReadLe16(src + 0x06u));
    s.agility = static_cast<i64>(ReadLe16(src + 0x08u));
    s.intelligence = static_cast<i64>(ReadLe16(src + 0x0Au));
    s.extra_stat = static_cast<i64>(ReadLe16(src + 0x0Cu));
    s.willpower = src[0x0Eu];
    for (usize r = 0u; r < sim_rules::kResistanceSlotCount; ++r) s.resistances[r] = src[0x0Fu + r];
    s.surprise_chance = src[0x18u];
    s.reprisal_chance = src[0x19u];
    s.critical_chance = src[0x1Au];
    s.evasion = src[0x1Bu];
    s.accuracy = src[0x1Cu];
}

[[nodiscard]] bool NeedsExtendedSidecar(const PartySimulationState& state) noexcept {
    if (state.limits.IsClassic()) return false;
    if (state.field_order.size() > 3u || state.battle_order.size() > 3u) return true;
    if (state.zenny > 9'999'999 || state.total_zenny_earned > 9'999'999) return true;
    if (state.roster.size() > kRetailCharacterSlots) return true;
    if (!state.extra_unlocked_genes.empty() || !state.extra_learned_abilities.empty()) return true;
    for (const auto& rec : state.roster) {
        if (rec.level > 99 || rec.exp > 9'999'999 || rec.base_stats.max_hp > 999 || rec.base_stats.max_ap > 999 ||
            rec.base_stats.power > 999 || rec.base_stats.defense > 999 || rec.base_stats.agility > 999 ||
            rec.base_stats.intelligence > 999 || rec.equip.accessories.size() > kRetailAccessorySlots) {
            return true;
        }
    }
    for (const auto& cat : state.inventory.categories) {
        if (cat.size() > kRetailInventorySlots) return true;
        for (const auto& s : cat) {
            if (s.count > 99) return true;
        }
    }
    return state.inventory.vital_items.size() > kRetailVitalSlots;
}

void SerializeExtendedSidecar(const PartySimulationState& state, std::vector<u8>& out) {
    out.clear();
    AppendU32(out, kSidecarMagic);
    AppendU32(out, kSidecarVersion);
    AppendI64(out, state.zenny);
    AppendI64(out, state.total_zenny_earned);

    AppendU32(out, static_cast<u32>(state.field_order.size()));
    for (const u32 id : state.field_order) AppendU32(out, id);
    AppendU32(out, static_cast<u32>(state.battle_order.size()));
    for (const u32 id : state.battle_order) AppendU32(out, id);

    AppendU32(out, static_cast<u32>(state.roster.size()));
    for (const auto& rec : state.roster) {
        AppendU32(out, rec.record_slot);
        AppendU32(out, rec.character_id);
        AppendI64(out, rec.level);
        AppendI64(out, rec.exp);
        AppendI64(out, rec.hp);
        AppendI64(out, rec.ap);
        AppendI64(out, rec.master_enroll_level);
        AppendI64(out, rec.base_stats.max_hp);
        AppendI64(out, rec.base_stats.max_ap);
        AppendI64(out, rec.base_stats.power);
        AppendI64(out, rec.base_stats.defense);
        AppendI64(out, rec.base_stats.agility);
        AppendI64(out, rec.base_stats.intelligence);
        AppendU32(out, static_cast<u32>(rec.equip.accessories.size()));
        for (const u32 acc : rec.equip.accessories) AppendU32(out, acc);
    }

    for (const auto& cat : state.inventory.categories) {
        AppendU32(out, static_cast<u32>(cat.size()));
        for (const auto& s : cat) {
            AppendU32(out, s.item_id);
            AppendI64(out, s.count);
        }
    }
}

[[nodiscard]] bool DeserializeExtendedSidecar(Span<const u8> sidecar, PartySimulationState& out) {
    usize pos = 0u;
    u32 magic = 0u;
    u32 version = 0u;
    if (!ConsumeU32(sidecar, pos, magic) || !ConsumeU32(sidecar, pos, version)) return false;
    if (magic != kSidecarMagic || version != kSidecarVersion) return false;
    if (!ConsumeI64(sidecar, pos, out.zenny) || !ConsumeI64(sidecar, pos, out.total_zenny_earned)) return false;

    u32 field_n = 0u;
    if (!ConsumeU32(sidecar, pos, field_n)) return false;
    out.field_order.resize(field_n);
    for (u32 i = 0u; i < field_n; ++i) {
        if (!ConsumeU32(sidecar, pos, out.field_order[i])) return false;
    }

    u32 battle_n = 0u;
    if (!ConsumeU32(sidecar, pos, battle_n)) return false;
    out.battle_order.resize(battle_n);
    for (u32 i = 0u; i < battle_n; ++i) {
        if (!ConsumeU32(sidecar, pos, out.battle_order[i])) return false;
    }

    u32 roster_n = 0u;
    if (!ConsumeU32(sidecar, pos, roster_n)) return false;
    if (roster_n > out.roster.size()) out.roster.resize(roster_n);
    for (u32 i = 0u; i < roster_n; ++i) {
        auto& rec = out.roster[i];
        u32 acc_n = 0u;
        if (!ConsumeU32(sidecar, pos, rec.record_slot) || !ConsumeU32(sidecar, pos, rec.character_id) ||
            !ConsumeI64(sidecar, pos, rec.level) || !ConsumeI64(sidecar, pos, rec.exp) ||
            !ConsumeI64(sidecar, pos, rec.hp) || !ConsumeI64(sidecar, pos, rec.ap) ||
            !ConsumeI64(sidecar, pos, rec.master_enroll_level) || !ConsumeI64(sidecar, pos, rec.base_stats.max_hp) ||
            !ConsumeI64(sidecar, pos, rec.base_stats.max_ap) || !ConsumeI64(sidecar, pos, rec.base_stats.power) ||
            !ConsumeI64(sidecar, pos, rec.base_stats.defense) || !ConsumeI64(sidecar, pos, rec.base_stats.agility) ||
            !ConsumeI64(sidecar, pos, rec.base_stats.intelligence) || !ConsumeU32(sidecar, pos, acc_n)) {
            return false;
        }
        rec.equip.accessories.resize(acc_n, 0u);
        for (u32 a = 0u; a < acc_n; ++a) {
            if (!ConsumeU32(sidecar, pos, rec.equip.accessories[a])) return false;
        }
    }

    for (auto& cat : out.inventory.categories) {
        u32 n = 0u;
        if (!ConsumeU32(sidecar, pos, n)) return false;
        cat.resize(n);
        for (u32 i = 0u; i < n; ++i) {
            if (!ConsumeU32(sidecar, pos, cat[i].item_id) || !ConsumeI64(sidecar, pos, cat[i].count)) return false;
        }
    }
    return true;
}

} // namespace

u16 ComputeRetailSaveChecksum(Span<const u8> block_bytes) noexcept {
    if (block_bytes.size() < kRetailSaveBlockSize) return 0u;
    u32 sum = 0u;
    for (usize i = 0u; i < kRetailSaveBlockSize; ++i) {
        if (i == kRetailSaveChecksumOffset || i == kRetailSaveChecksumOffset + 1u) continue;
        sum += block_bytes[i];
    }
    return static_cast<u16>(sum & 0xFFFFu);
}

bool VerifyRetailSaveChecksum(Span<const u8> block_bytes) noexcept {
    if (block_bytes.size() < kRetailSaveBlockSize) return false;
    const u16 stored = ReadLe16(block_bytes.data() + kRetailSaveChecksumOffset);
    return stored == ComputeRetailSaveChecksum(block_bytes);
}

void ProjectToSaveImage(const PartySimulationState& state, SaveBlockImage& out) {
    out.retail_block.fill(0u);
    out.extended_sidecar.clear();
    u8* blk = out.retail_block.data();

    for (usize i = 0u; i < 4u; ++i) blk[kOffScriptVars + i] = state.script_vars[i];
    WriteLe16(blk + kOffAreaId, static_cast<u16>(state.area_id & 0xFFFFu));
    blk[kOffEntryFacing] = state.entry_facing;
    WriteLe32(blk + kOffEntryX, state.entry_x_fixed);
    WriteLe32(blk + kOffEntryY, state.entry_y_fixed);
    blk[kOffWindowStyle] = state.window_style;
    blk[kOffWindowClut] = state.window_clut;

    const usize char_n = std::min<usize>(state.roster.size(), kRetailCharacterSlots);
    for (usize c = 0u; c < char_n; ++c) {
        const auto& rec = state.roster[c];
        u8* dst = blk + kOffCharacters + c * kCharRecordStride;
        const usize name_n = std::min<usize>(rec.name.size(), 5u);
        for (usize i = 0u; i < name_n; ++i) dst[i] = static_cast<u8>(rec.name[i]);
        dst[0x05u] = static_cast<u8>(rec.character_id & 0xFFu);
        dst[0x06u] = ClampU8(rec.level);
        dst[0x07u] = rec.party_flags;
        WriteLe32(dst + 0x08u, ClampU32(rec.exp));
        WriteLe16(dst + 0x0Cu, rec.status);
        dst[0x0Eu] = static_cast<u8>(rec.equip.weapon & 0xFFu);
        dst[0x0Fu] = static_cast<u8>(rec.equip.shield & 0xFFu);
        dst[0x10u] = static_cast<u8>(rec.equip.helmet & 0xFFu);
        dst[0x11u] = static_cast<u8>(rec.equip.armor & 0xFFu);
        dst[0x12u] = rec.equip.accessories.size() > 0u ? static_cast<u8>(rec.equip.accessories[0u] & 0xFFu) : 0u;
        dst[0x13u] = rec.equip.accessories.size() > 1u ? static_cast<u8>(rec.equip.accessories[1u] & 0xFFu) : 0u;
        WriteLe16(dst + 0x14u, ClampU16(rec.hp));
        WriteLe16(dst + 0x16u, ClampU16(rec.ap));
        dst[0x18u] = rec.willpower;
        dst[0x19u] = rec.inoculations;
        dst[0x1Au] = rec.fatigue;
        dst[0x1Bu] = static_cast<u8>(rec.master_id & 0xFFu);
        WriteStatsBlock(dst + 0x1Cu, rec.derived_stats);
        WriteStatsBlock(dst + 0x3Cu, rec.base_stats);

        const auto copy_ab = [](u8* out_ab, const std::vector<u32>& src) {
            const usize n = std::min<usize>(src.size(), kRetailAbilityGroupSlots);
            for (usize i = 0u; i < n; ++i) out_ab[i] = static_cast<u8>(src[i] & 0xFFu);
        };
        copy_ab(dst + 0x5Cu, rec.abilities.healing);
        copy_ab(dst + 0x66u, rec.abilities.assist);
        copy_ab(dst + 0x70u, rec.abilities.attack);
        copy_ab(dst + 0x7Au, rec.abilities.skill);

        dst[0x84u] = ClampU8(rec.master_enroll_level);
        dst[0x85u] = static_cast<u8>(static_cast<i8>(std::clamp<i64>(rec.master_mods.hp, -128, 127)));
        dst[0x86u] = static_cast<u8>(static_cast<i8>(std::clamp<i64>(rec.master_mods.ap, -128, 127)));
        dst[0x87u] = static_cast<u8>(static_cast<i8>(std::clamp<i64>(rec.master_mods.power, -128, 127)));
        dst[0x88u] = static_cast<u8>(static_cast<i8>(std::clamp<i64>(rec.master_mods.defense, -128, 127)));
        dst[0x89u] = static_cast<u8>(static_cast<i8>(std::clamp<i64>(rec.master_mods.agility, -128, 127)));
        dst[0x8Au] = static_cast<u8>(static_cast<i8>(std::clamp<i64>(rec.master_mods.intelligence, -128, 127)));
    }

    std::memcpy(blk + kOffEventFlags, state.scene_event_flags.data(), kRetailEventFlagBytes);
    WriteLe32(blk + kOffZenny, ClampU32(state.zenny));

    blk[kOffParty + 0u] = state.formation;
    blk[kOffParty + 1u] = state.party_menu_flags;
    for (usize i = 0u; i < 3u; ++i) {
        blk[kOffParty + 2u + i] =
            i < state.field_order.size() ? static_cast<u8>(state.field_order[i] & 0xFFu) : static_cast<u8>(0xFFu);
        blk[kOffParty + 5u + i] =
            i < state.battle_order.size() ? static_cast<u8>(state.battle_order[i] & 0xFFu) : static_cast<u8>(0xFFu);
    }

    for (usize w = 0u; w < kRetailLearnedAbilityWords; ++w) {
        WriteLe32(blk + kOffLearnedAbilities + w * 4u, state.learned_abilities_bits[w]);
    }
    blk[kOffPlayClock + 0u] = static_cast<u8>(std::min<u16>(state.play_hours, 99u));
    blk[kOffPlayClock + 1u] = state.play_minutes;
    blk[kOffPlayClock + 2u] = state.play_seconds;
    blk[kOffPlayClock + 3u] = state.play_frames;

    blk[kOffEmiLoadedChar] = state.emi_loaded_character_index;
    blk[kOffGameFlags] = state.game_flags;
    WriteLe32(blk + kOffBattleCount, state.battle_count);
    WriteLe32(blk + kOffTotalZenny, ClampU32(state.total_zenny_earned));
    WriteLe32(blk + kOffChestsOpened, state.chests_opened);
    WriteLe32(blk + kOffSearchSpots, state.search_spots_found);
    WriteLe32(blk + kOffFishingSessions, state.fishing_sessions);

    for (usize cat = 0u; cat < 4u; ++cat) {
        const auto& slots = state.inventory.categories[cat];
        const usize n = std::min<usize>(slots.size(), kRetailInventorySlots);
        for (usize i = 0u; i < n; ++i) {
            blk[kOffInventoryIds + cat * kRetailInventorySlots + i] = static_cast<u8>(slots[i].item_id & 0xFFu);
            blk[kOffInventoryCounts + cat * kRetailInventorySlots + i] = ClampU8(slots[i].count);
        }
    }
    for (usize i = 0u; i < std::min<usize>(state.inventory.vital_items.size(), kRetailVitalSlots); ++i) {
        blk[kOffVitalItems + i] = static_cast<u8>(state.inventory.vital_items[i] & 0xFFu);
    }
    for (usize i = 0u; i < std::min<usize>(state.inventory.ability_stock.size(), kRetailAbilityStockSlots); ++i) {
        blk[kOffAbilityStock + i] = static_cast<u8>(state.inventory.ability_stock[i] & 0xFFu);
    }

    blk[kOffMasterStreak] = state.master_battle_streak;
    std::memcpy(blk + kOffGeneCombos, state.recorded_gene_combos.data(), kRetailGeneComboBytes);
    WriteLe32(blk + kOffFoundGenes, static_cast<u32>(state.unlocked_genes_mask & 0xFFFFFFFFu));
    std::memcpy(blk + kOffMastersMet, state.masters_met.data(), kRetailMasterFlagBytes);
    std::memcpy(blk + kOffMastersApprenticed, state.masters_apprenticed.data(), kRetailMasterFlagBytes);

    // SaveSlotSummary at 0xCA0 (matches SAVE_BuildSlotImage in shop/00/menu_save_slots.c).
    u8* sum = blk + kOffSummary;
    if (!state.roster.empty()) {
        const auto& leader = state.roster[0u];
        const usize nlen = std::min<usize>(leader.name.size(), 5u);
        for (usize i = 0u; i < nlen; ++i) sum[i] = static_cast<u8>(leader.name[i]);
        sum[0x08u] = ClampU8(leader.level);
        WriteLe32(sum + 0x10u, ClampU32(leader.exp));
    }
    for (usize i = 0u; i < 3u; ++i) {
        const u8 fid = blk[kOffParty + 2u + i];
        if (fid == 4u) {
            const u8 mode = static_cast<u8>(state.emi_loaded_character_index & 0x7Fu);
            if (mode != 5u && mode != 0x0Cu) {
                sum[0x05u + i] = 0x0Bu;
                continue;
            }
        }
        sum[0x05u + i] = fid;
    }
    sum[0x09u] = state.window_style;
    sum[0x0Au] = state.window_clut;
    std::memcpy(sum + 0x0Cu, blk + kOffPlayClock, 4u);
    sum[0x14u] = state.TestEventFlag(kSummaryEventFlag) ? 1u : 0u;

    out.checksum = ComputeRetailSaveChecksum(out.retail_block);
    WriteLe16(blk + kRetailSaveChecksumOffset, out.checksum);

    if (NeedsExtendedSidecar(state)) {
        SerializeExtendedSidecar(state, out.extended_sidecar);
    }
}

Expected<void, Str> RestoreFromSaveImage(const SaveBlockImage& image, PartySimulationState& out,
                                         const data::PrototypeCatalog* catalog) {
    if (!VerifyRetailSaveChecksum(image.retail_block)) {
        return std::unexpected(Str{"retail save block checksum mismatch"});
    }
    const u8* blk = image.retail_block.data();

    for (usize i = 0u; i < 4u; ++i) out.script_vars[i] = blk[kOffScriptVars + i];
    out.area_id = ReadLe16(blk + kOffAreaId);
    out.entry_facing = blk[kOffEntryFacing];
    out.entry_x_fixed = ReadLe32(blk + kOffEntryX);
    out.entry_y_fixed = ReadLe32(blk + kOffEntryY);
    out.window_style = blk[kOffWindowStyle];
    out.window_clut = blk[kOffWindowClut];

    out.roster.resize(kRetailCharacterSlots);
    for (usize c = 0u; c < kRetailCharacterSlots; ++c) {
        auto& rec = out.roster[c];
        const u8* src = blk + kOffCharacters + c * kCharRecordStride;
        rec.record_slot = static_cast<u32>(c);
        rec.name.clear();
        for (usize i = 0u; i < 5u && src[i] != 0u; ++i) rec.name.push_back(static_cast<char>(src[i]));
        rec.character_id = src[0x05u];
        rec.level = src[0x06u];
        rec.party_flags = src[0x07u];
        rec.exp = static_cast<i64>(ReadLe32(src + 0x08u));
        rec.status = ReadLe16(src + 0x0Cu);
        rec.equip.weapon = src[0x0Eu];
        rec.equip.shield = src[0x0Fu];
        rec.equip.helmet = src[0x10u];
        rec.equip.armor = src[0x11u];
        rec.equip.accessories = {src[0x12u], src[0x13u]};
        rec.hp = static_cast<i64>(ReadLe16(src + 0x14u));
        rec.ap = static_cast<i64>(ReadLe16(src + 0x16u));
        rec.willpower = src[0x18u];
        rec.inoculations = src[0x19u];
        rec.fatigue = src[0x1Au];
        rec.master_id = src[0x1Bu];
        ReadStatsBlock(src + 0x1Cu, rec.derived_stats);
        ReadStatsBlock(src + 0x3Cu, rec.base_stats);

        const auto read_ab = [](const u8* in_ab, std::vector<u32>& dst) {
            dst.clear();
            for (usize i = 0u; i < kRetailAbilityGroupSlots; ++i) {
                if (in_ab[i] != 0u) dst.push_back(in_ab[i]);
            }
        };
        read_ab(src + 0x5Cu, rec.abilities.healing);
        read_ab(src + 0x66u, rec.abilities.assist);
        read_ab(src + 0x70u, rec.abilities.attack);
        read_ab(src + 0x7Au, rec.abilities.skill);

        rec.master_enroll_level = src[0x84u];
        rec.master_mods.hp = static_cast<i8>(src[0x85u]);
        rec.master_mods.ap = static_cast<i8>(src[0x86u]);
        rec.master_mods.power = static_cast<i8>(src[0x87u]);
        rec.master_mods.defense = static_cast<i8>(src[0x88u]);
        rec.master_mods.agility = static_cast<i8>(src[0x89u]);
        rec.master_mods.intelligence = static_cast<i8>(src[0x8Au]);
    }

    std::memcpy(out.scene_event_flags.data(), blk + kOffEventFlags, kRetailEventFlagBytes);
    out.zenny = static_cast<i64>(ReadLe32(blk + kOffZenny));

    out.formation = blk[kOffParty + 0u];
    out.party_menu_flags = blk[kOffParty + 1u];
    out.field_order.clear();
    out.battle_order.clear();
    for (usize i = 0u; i < 3u; ++i) {
        const u8 fid = blk[kOffParty + 2u + i];
        if (fid != 0xFFu) out.field_order.push_back(fid);
        const u8 bid = blk[kOffParty + 5u + i];
        if (bid != 0xFFu) out.battle_order.push_back(bid);
    }

    for (usize w = 0u; w < kRetailLearnedAbilityWords; ++w) {
        out.learned_abilities_bits[w] = ReadLe32(blk + kOffLearnedAbilities + w * 4u);
    }
    out.play_hours = blk[kOffPlayClock + 0u];
    out.play_minutes = blk[kOffPlayClock + 1u];
    out.play_seconds = blk[kOffPlayClock + 2u];
    out.play_frames = blk[kOffPlayClock + 3u];
    out.emi_loaded_character_index = blk[kOffEmiLoadedChar];
    out.game_flags = blk[kOffGameFlags];
    out.battle_count = ReadLe32(blk + kOffBattleCount);
    out.total_zenny_earned = static_cast<i64>(ReadLe32(blk + kOffTotalZenny));
    out.chests_opened = ReadLe32(blk + kOffChestsOpened);
    out.search_spots_found = ReadLe32(blk + kOffSearchSpots);
    out.fishing_sessions = ReadLe32(blk + kOffFishingSessions);

    for (usize cat = 0u; cat < 4u; ++cat) {
        auto& slots = out.inventory.categories[cat];
        slots.clear();
        for (usize i = 0u; i < kRetailInventorySlots; ++i) {
            const u8 id = blk[kOffInventoryIds + cat * kRetailInventorySlots + i];
            const u8 cnt = blk[kOffInventoryCounts + cat * kRetailInventorySlots + i];
            if (id != 0u && cnt != 0u) slots.push_back(InventoryStack{.item_id = id, .count = cnt});
        }
    }
    out.inventory.vital_items.clear();
    for (usize i = 0u; i < kRetailVitalSlots; ++i) {
        const u8 vid = blk[kOffVitalItems + i];
        if (vid != 0u) out.inventory.vital_items.push_back(vid);
    }
    out.inventory.ability_stock.clear();
    for (usize i = 0u; i < kRetailAbilityStockSlots; ++i) {
        const u8 aid = blk[kOffAbilityStock + i];
        if (aid != 0u) out.inventory.ability_stock.push_back(aid);
    }

    out.master_battle_streak = blk[kOffMasterStreak];
    std::memcpy(out.recorded_gene_combos.data(), blk + kOffGeneCombos, kRetailGeneComboBytes);
    out.unlocked_genes_mask = static_cast<u64>(ReadLe32(blk + kOffFoundGenes));
    std::memcpy(out.masters_met.data(), blk + kOffMastersMet, kRetailMasterFlagBytes);
    std::memcpy(out.masters_apprenticed.data(), blk + kOffMastersApprenticed, kRetailMasterFlagBytes);

    if (!out.limits.IsClassic() && !image.extended_sidecar.empty()) {
        if (!DeserializeExtendedSidecar(image.extended_sidecar, out)) {
            return std::unexpected(Str{"corrupt extended modern save sidecar"});
        }
    }

    if (catalog != nullptr) {
        for (auto& rec : out.roster) {
            RebuildCharacterStats(rec, catalog, out.limits, out.char_stat_bonuses);
        }
    }
    return {};
}

std::vector<u8> PackMemcardFileFrame(const SaveBlockImage& image, StrView title, u8 icon_type, u8 block_count) {
    const usize tail_bytes = image.extended_sidecar.empty() ? 0u : (4u + image.extended_sidecar.size());
    const usize total_needed = kSidecarTailOffset + tail_bytes;
    const usize total_size = total_needed <= kRetailSaveSlotPayloadSize
                                 ? kRetailSaveSlotPayloadSize
                                 : ((total_needed + kRetailSaveSlotPayloadSize - 1u) / kRetailSaveSlotPayloadSize) *
                                       kRetailSaveSlotPayloadSize;
    std::vector<u8> frame(total_size, 0u);

    // PS1 'SC' save file header at [0x000..0x1FF].
    frame[0u] = static_cast<u8>('S');
    frame[1u] = static_cast<u8>('C');
    frame[2u] = icon_type;
    frame[3u] = block_count;
    const usize title_len = std::min<usize>(title.size(), 63u);
    for (usize i = 0u; i < title_len; ++i) frame[4u + i] = static_cast<u8>(title[i]);

    // Retail 0x10B0 SaveData payload at [0x200..0x12AF].
    std::memcpy(frame.data() + kRetailSaveHeaderSize, image.retail_block.data(), kRetailSaveBlockSize);

    // Optional lossless modern sidecar in unused tail starting at 0x12B0.
    if (!image.extended_sidecar.empty()) {
        WriteLe32(frame.data() + kSidecarTailOffset, static_cast<u32>(image.extended_sidecar.size()));
        std::memcpy(frame.data() + kSidecarTailOffset + 4u, image.extended_sidecar.data(),
                    image.extended_sidecar.size());
    }
    return frame;
}

Expected<SaveBlockImage, Str> UnpackMemcardFileFrame(Span<const u8> frame_bytes) {
    if (frame_bytes.size() < kRetailSaveFileSize) {
        return std::unexpected(Str{"memory card save frame smaller than 0x12B0 bytes"});
    }
    if (frame_bytes[0u] != static_cast<u8>('S') || frame_bytes[1u] != static_cast<u8>('C')) {
        return std::unexpected(Str{"invalid PS1 save header magic (expected 'SC')"});
    }
    SaveBlockImage img{};
    std::memcpy(img.retail_block.data(), frame_bytes.data() + kRetailSaveHeaderSize, kRetailSaveBlockSize);
    if (!VerifyRetailSaveChecksum(img.retail_block)) {
        return std::unexpected(Str{"PS1 save checksum verification failed"});
    }
    img.checksum = ReadLe16(img.retail_block.data() + kRetailSaveChecksumOffset);

    if (frame_bytes.size() >= kSidecarTailOffset + 8u) {
        const u32 sidecar_len = ReadLe32(frame_bytes.data() + kSidecarTailOffset);
        if (sidecar_len >= 8u && kSidecarTailOffset + 4u + sidecar_len <= frame_bytes.size()) {
            const u32 magic = ReadLe32(frame_bytes.data() + kSidecarTailOffset + 4u);
            if (magic == kSidecarMagic) {
                img.extended_sidecar.assign(frame_bytes.begin() + static_cast<::core::isize>(kSidecarTailOffset + 4u),
                                            frame_bytes.begin() +
                                                static_cast<::core::isize>(kSidecarTailOffset + 4u + sidecar_len));
            }
        }
    }
    return img;
}

} // namespace bof3::sim_party
