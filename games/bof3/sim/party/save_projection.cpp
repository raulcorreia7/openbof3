#include <bof3/sim/party/save_projection.hpp>
#include <engine/core/bytes.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>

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

constexpr usize kStatPower = 0x04u;
constexpr usize kStatDefense = 0x06u;
constexpr usize kStatAgility = 0x08u;
constexpr usize kStatIntelligence = 0x0Au;
constexpr usize kStatExtra = 0x0Cu;
constexpr usize kStatWillpower = 0x0Eu;
constexpr usize kStatResistances = 0x0Fu;
constexpr usize kStatSurprise = 0x18u;
constexpr usize kStatReprisal = 0x19u;
constexpr usize kStatCritical = 0x1Au;
constexpr usize kStatEvasion = 0x1Bu;
constexpr usize kStatAccuracy = 0x1Cu;
constexpr usize kCharId = 0x05u;
constexpr usize kCharLevel = 0x06u;
constexpr usize kCharPartyFlags = 0x07u;
constexpr usize kCharExperience = 0x08u;
constexpr usize kCharStatus = 0x0Cu;
constexpr usize kCharWeapon = 0x0Eu;
constexpr usize kCharShield = 0x0Fu;
constexpr usize kCharHelmet = 0x10u;
constexpr usize kCharArmor = 0x11u;
constexpr usize kCharAccessoryA = 0x12u;
constexpr usize kCharAccessoryB = 0x13u;
constexpr usize kCharHp = 0x14u;
constexpr usize kCharAp = 0x16u;
constexpr usize kCharWillpower = 0x18u;
constexpr usize kCharInoculations = 0x19u;
constexpr usize kCharFatigue = 0x1Au;
constexpr usize kCharMaster = 0x1Bu;
constexpr usize kCharDerivedStats = 0x1Cu;
constexpr usize kCharBaseStats = 0x3Cu;
constexpr usize kCharHealing = 0x5Cu;
constexpr usize kCharAssist = 0x66u;
constexpr usize kCharAttack = 0x70u;
constexpr usize kCharSkill = 0x7Au;
constexpr usize kCharEnrollLevel = 0x84u;
constexpr usize kCharMasterHp = 0x85u;
constexpr usize kCharMasterAp = 0x86u;
constexpr usize kCharMasterPower = 0x87u;
constexpr usize kCharMasterDefense = 0x88u;
constexpr usize kCharMasterAgility = 0x89u;
constexpr usize kCharMasterIntelligence = 0x8Au;
constexpr usize kSummaryParty = 0x05u;
constexpr usize kSummaryLevel = 0x08u;
constexpr usize kSummaryStyle = 0x09u;
constexpr usize kSummaryClut = 0x0Au;
constexpr usize kSummaryClock = 0x0Cu;
constexpr usize kSummaryExp = 0x10u;
constexpr usize kSummaryEvent = 0x14u;

constexpr usize kNameBytes = 5u;
constexpr usize kPartySlots = 3u;
constexpr usize kBattleOrderOffset = 2u + kPartySlots;
constexpr usize kClockBytes = 4u;
constexpr usize kScriptBytes = 4u;
constexpr usize kClockFrame = kClockBytes - 1;
constexpr i64 kMaxSummaryValue = 9'999'999;
constexpr i64 kMaxBaseStat = 999;
constexpr u16 kMaxHours = 99u;
constexpr i64 kMaxLevel = 99;
constexpr u8 kEmptySlot = 0xffu;
constexpr u8 kRei = 4u;
constexpr u8 kAdult = 5u;
constexpr u8 kAlternate = 0x0cu;
constexpr u8 kHiddenPortrait = 0x0bu;
constexpr u8 kFormMask = 0x7fu;
constexpr usize kCardTitleLimit = 63u;
constexpr usize kCardTitleStart = 4u;
constexpr usize kCardBlockCount = 3u;

void AppendU32(std::vector<u8>& out, u32 v) {
    ::core::AppendLe<u32>(out, v);
}
void AppendI64(std::vector<u8>& out, i64 v) {
    ::core::AppendLe<u64>(out, static_cast<u64>(v));
}

template <std::integral T> bool Consume(Span<const u8> data, usize& pos, T& value) noexcept {
    if (pos > data.size() || data.size() - pos < sizeof(T)) return false;
    value = std::bit_cast<T>(::core::LoadLe<std::make_unsigned_t<T>>(data.data() + pos));
    pos += sizeof(T);
    return true;
}
template <std::unsigned_integral T> T SaveValue(i64 value) noexcept {
    if (value <= 0) return {};
    if (!std::in_range<T>(value)) return std::numeric_limits<T>::max();
    return static_cast<T>(value);
}
i64 MasterModifier(u8 value) noexcept {
    constexpr auto kSignBit = 1u << (std::numeric_limits<u8>::digits - 1);
    return static_cast<i64>(value ^ kSignBit) - kSignBit;
}

void WriteStatsBlock(u8* dst, const CharacterStatsBlock& s) noexcept {
    ::core::StoreLe<u16>(dst + 0x00u, SaveValue<u16>(s.max_hp));
    ::core::StoreLe<u16>(dst + 0x02u, SaveValue<u16>(s.max_ap));
    ::core::StoreLe<u16>(dst + kStatPower, SaveValue<u16>(s.power));
    ::core::StoreLe<u16>(dst + kStatDefense, SaveValue<u16>(s.defense));
    ::core::StoreLe<u16>(dst + kStatAgility, SaveValue<u16>(s.agility));
    ::core::StoreLe<u16>(dst + kStatIntelligence, SaveValue<u16>(s.intelligence));
    ::core::StoreLe<u16>(dst + kStatExtra, SaveValue<u16>(s.extra_stat));
    dst[kStatWillpower] = s.willpower;
    for (usize r = 0u; r < sim_rules::kResistanceSlotCount; ++r) dst[kStatResistances + r] = s.resistances[r];
    dst[kStatSurprise] = s.surprise_chance;
    dst[kStatReprisal] = s.reprisal_chance;
    dst[kStatCritical] = s.critical_chance;
    dst[kStatEvasion] = s.evasion;
    dst[kStatAccuracy] = s.accuracy;
}

void ReadStatsBlock(const u8* src, CharacterStatsBlock& s) noexcept {
    s.max_hp = static_cast<i64>(::core::LoadLe<u16>(src + 0x00u));
    s.max_ap = static_cast<i64>(::core::LoadLe<u16>(src + 0x02u));
    s.power = static_cast<i64>(::core::LoadLe<u16>(src + kStatPower));
    s.defense = static_cast<i64>(::core::LoadLe<u16>(src + kStatDefense));
    s.agility = static_cast<i64>(::core::LoadLe<u16>(src + kStatAgility));
    s.intelligence = static_cast<i64>(::core::LoadLe<u16>(src + kStatIntelligence));
    s.extra_stat = static_cast<i64>(::core::LoadLe<u16>(src + kStatExtra));
    s.willpower = src[kStatWillpower];
    for (usize r = 0u; r < sim_rules::kResistanceSlotCount; ++r) s.resistances[r] = src[kStatResistances + r];
    s.surprise_chance = src[kStatSurprise];
    s.reprisal_chance = src[kStatReprisal];
    s.critical_chance = src[kStatCritical];
    s.evasion = src[kStatEvasion];
    s.accuracy = src[kStatAccuracy];
}

[[nodiscard]] bool NeedsExtendedSidecar(const PartySimulationState& state) noexcept {
    if (state.limits.IsClassic()) return false;
    if (state.field_order.size() > kPartySlots || state.battle_order.size() > kPartySlots) return true;
    if (state.zenny > kMaxSummaryValue || state.total_zenny_earned > kMaxSummaryValue) return true;
    if (state.roster.size() > kRetailCharacterSlots) return true;
    if (!state.extra_unlocked_genes.empty() || !state.extra_learned_abilities.empty()) return true;
    for (const auto& rec : state.roster) {
        if (rec.level > kMaxLevel || rec.exp > kMaxSummaryValue || rec.base_stats.max_hp > kMaxBaseStat ||
            rec.base_stats.max_ap > kMaxBaseStat || rec.base_stats.power > kMaxBaseStat ||
            rec.base_stats.defense > kMaxBaseStat || rec.base_stats.agility > kMaxBaseStat ||
            rec.base_stats.intelligence > kMaxBaseStat || rec.equip.accessories.size() > kRetailAccessorySlots) {
            return true;
        }
    }
    for (const auto& cat : state.inventory.categories) {
        if (cat.size() > kRetailInventorySlots) return true;
        for (const auto& s : cat) {
            constexpr i64 kMaxItemCount = 99;
            if (s.count > kMaxItemCount) return true;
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
    if (!Consume(sidecar, pos, magic) || !Consume(sidecar, pos, version)) return false;
    if (magic != kSidecarMagic || version != kSidecarVersion) return false;
    if (!Consume(sidecar, pos, out.zenny) || !Consume(sidecar, pos, out.total_zenny_earned)) return false;

    u32 field_n = 0u;
    if (!Consume(sidecar, pos, field_n)) return false;
    out.field_order.resize(field_n);
    for (u32 i = 0u; i < field_n; ++i) {
        if (!Consume(sidecar, pos, out.field_order[i])) return false;
    }

    u32 battle_n = 0u;
    if (!Consume(sidecar, pos, battle_n)) return false;
    out.battle_order.resize(battle_n);
    for (u32 i = 0u; i < battle_n; ++i) {
        if (!Consume(sidecar, pos, out.battle_order[i])) return false;
    }

    u32 roster_n = 0u;
    if (!Consume(sidecar, pos, roster_n)) return false;
    if (roster_n > out.roster.size()) out.roster.resize(roster_n);
    for (u32 i = 0u; i < roster_n; ++i) {
        auto& rec = out.roster[i];
        u32 acc_n = 0u;
        if (!Consume(sidecar, pos, rec.record_slot) || !Consume(sidecar, pos, rec.character_id) ||
            !Consume(sidecar, pos, rec.level) || !Consume(sidecar, pos, rec.exp) || !Consume(sidecar, pos, rec.hp) ||
            !Consume(sidecar, pos, rec.ap) || !Consume(sidecar, pos, rec.master_enroll_level) ||
            !Consume(sidecar, pos, rec.base_stats.max_hp) || !Consume(sidecar, pos, rec.base_stats.max_ap) ||
            !Consume(sidecar, pos, rec.base_stats.power) || !Consume(sidecar, pos, rec.base_stats.defense) ||
            !Consume(sidecar, pos, rec.base_stats.agility) || !Consume(sidecar, pos, rec.base_stats.intelligence) ||
            !Consume(sidecar, pos, acc_n)) {
            return false;
        }
        rec.equip.accessories.resize(acc_n, 0u);
        for (u32 a = 0u; a < acc_n; ++a) {
            if (!Consume(sidecar, pos, rec.equip.accessories[a])) return false;
        }
    }

    for (auto& cat : out.inventory.categories) {
        u32 n = 0u;
        if (!Consume(sidecar, pos, n)) return false;
        cat.resize(n);
        for (u32 i = 0u; i < n; ++i) {
            if (!Consume(sidecar, pos, cat[i].item_id) || !Consume(sidecar, pos, cat[i].count)) return false;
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
    return static_cast<u16>(sum);
}

bool VerifyRetailSaveChecksum(Span<const u8> block_bytes) noexcept {
    if (block_bytes.size() < kRetailSaveBlockSize) return false;
    const u16 stored = ::core::LoadLe<u16>(block_bytes.data() + kRetailSaveChecksumOffset);
    return stored == ComputeRetailSaveChecksum(block_bytes);
}

void ProjectToSaveImage(const PartySimulationState& state, SaveBlockImage& out) {
    out.retail_block.fill(0u);
    out.extended_sidecar.clear();
    u8* blk = out.retail_block.data();

    for (usize i = 0u; i < kScriptBytes; ++i) blk[kOffScriptVars + i] = state.script_vars[i];
    ::core::StoreLe<u16>(blk + kOffAreaId, static_cast<u16>(state.area_id));
    blk[kOffEntryFacing] = state.entry_facing;
    ::core::StoreLe<u32>(blk + kOffEntryX, state.entry_x_fixed);
    ::core::StoreLe<u32>(blk + kOffEntryY, state.entry_y_fixed);
    blk[kOffWindowStyle] = state.window_style;
    blk[kOffWindowClut] = state.window_clut;

    const usize char_n = std::min<usize>(state.roster.size(), kRetailCharacterSlots);
    for (usize c = 0u; c < char_n; ++c) {
        const auto& rec = state.roster[c];
        u8* dst = blk + kOffCharacters + c * kCharRecordStride;
        const usize name_n = std::min<usize>(rec.name.size(), kNameBytes);
        for (usize i = 0u; i < name_n; ++i) dst[i] = static_cast<u8>(rec.name[i]);
        dst[kCharId] = static_cast<u8>(rec.character_id);
        dst[kCharLevel] = SaveValue<u8>(rec.level);
        dst[kCharPartyFlags] = rec.party_flags;
        ::core::StoreLe<u32>(dst + kCharExperience, SaveValue<u32>(rec.exp));
        ::core::StoreLe<u16>(dst + kCharStatus, rec.status);
        dst[kCharWeapon] = static_cast<u8>(rec.equip.weapon);
        dst[kCharShield] = static_cast<u8>(rec.equip.shield);
        dst[kCharHelmet] = static_cast<u8>(rec.equip.helmet);
        dst[kCharArmor] = static_cast<u8>(rec.equip.armor);
        dst[kCharAccessoryA] = !rec.equip.accessories.empty() ? static_cast<u8>(rec.equip.accessories[0u]) : 0u;
        dst[kCharAccessoryB] = rec.equip.accessories.size() > 1u ? static_cast<u8>(rec.equip.accessories[1u]) : 0u;
        ::core::StoreLe<u16>(dst + kCharHp, SaveValue<u16>(rec.hp));
        ::core::StoreLe<u16>(dst + kCharAp, SaveValue<u16>(rec.ap));
        dst[kCharWillpower] = rec.willpower;
        dst[kCharInoculations] = rec.inoculations;
        dst[kCharFatigue] = rec.fatigue;
        dst[kCharMaster] = static_cast<u8>(rec.master_id);
        WriteStatsBlock(dst + kCharDerivedStats, rec.derived_stats);
        WriteStatsBlock(dst + kCharBaseStats, rec.base_stats);

        const auto copy_ab = [](u8* out_ab, const std::vector<u32>& src) {
            const usize n = std::min<usize>(src.size(), kRetailAbilityGroupSlots);
            for (usize i = 0u; i < n; ++i) out_ab[i] = static_cast<u8>(src[i]);
        };
        copy_ab(dst + kCharHealing, rec.abilities.healing);
        copy_ab(dst + kCharAssist, rec.abilities.assist);
        copy_ab(dst + kCharAttack, rec.abilities.attack);
        copy_ab(dst + kCharSkill, rec.abilities.skill);

        dst[kCharEnrollLevel] = SaveValue<u8>(rec.master_enroll_level);
        dst[kCharMasterHp] = static_cast<u8>(static_cast<i8>(
            std::clamp<i64>(rec.master_mods.hp, std::numeric_limits<i8>::min(), std::numeric_limits<i8>::max())));
        dst[kCharMasterAp] = static_cast<u8>(static_cast<i8>(
            std::clamp<i64>(rec.master_mods.ap, std::numeric_limits<i8>::min(), std::numeric_limits<i8>::max())));
        dst[kCharMasterPower] = static_cast<u8>(static_cast<i8>(
            std::clamp<i64>(rec.master_mods.power, std::numeric_limits<i8>::min(), std::numeric_limits<i8>::max())));
        dst[kCharMasterDefense] = static_cast<u8>(static_cast<i8>(
            std::clamp<i64>(rec.master_mods.defense, std::numeric_limits<i8>::min(), std::numeric_limits<i8>::max())));
        dst[kCharMasterAgility] = static_cast<u8>(static_cast<i8>(
            std::clamp<i64>(rec.master_mods.agility, std::numeric_limits<i8>::min(), std::numeric_limits<i8>::max())));
        dst[kCharMasterIntelligence] = static_cast<u8>(static_cast<i8>(std::clamp<i64>(
            rec.master_mods.intelligence, std::numeric_limits<i8>::min(), std::numeric_limits<i8>::max())));
    }

    std::memcpy(blk + kOffEventFlags, state.scene_event_flags.data(), kRetailEventFlagBytes);
    ::core::StoreLe<u32>(blk + kOffZenny, SaveValue<u32>(state.zenny));

    blk[kOffParty + 0u] = state.formation;
    blk[kOffParty + 1u] = state.party_menu_flags;
    for (usize i = 0u; i < kPartySlots; ++i) {
        blk[kOffParty + 2u + i] =
            i < state.field_order.size() ? static_cast<u8>(state.field_order[i]) : static_cast<u8>(kEmptySlot);
        blk[kOffParty + kBattleOrderOffset + i] =
            i < state.battle_order.size() ? static_cast<u8>(state.battle_order[i]) : static_cast<u8>(kEmptySlot);
    }

    for (usize w = 0u; w < kRetailLearnedAbilityWords; ++w) {
        ::core::StoreLe<u32>(blk + kOffLearnedAbilities + w * sizeof(u32), state.learned_abilities_bits[w]);
    }
    blk[kOffPlayClock + 0u] = static_cast<u8>(std::min<u16>(state.play_hours, kMaxHours));
    blk[kOffPlayClock + 1u] = state.play_minutes;
    blk[kOffPlayClock + 2u] = state.play_seconds;
    blk[kOffPlayClock + kClockFrame] = state.play_frames;

    blk[kOffEmiLoadedChar] = state.emi_loaded_character_index;
    blk[kOffGameFlags] = state.game_flags;
    ::core::StoreLe<u32>(blk + kOffBattleCount, state.battle_count);
    ::core::StoreLe<u32>(blk + kOffTotalZenny, SaveValue<u32>(state.total_zenny_earned));
    ::core::StoreLe<u32>(blk + kOffChestsOpened, state.chests_opened);
    ::core::StoreLe<u32>(blk + kOffSearchSpots, state.search_spots_found);
    ::core::StoreLe<u32>(blk + kOffFishingSessions, state.fishing_sessions);

    for (usize cat = 0u; cat < std::tuple_size_v<decltype(InventoryBag::categories)>; ++cat) {
        const auto& slots = state.inventory.categories[cat];
        const usize n = std::min<usize>(slots.size(), kRetailInventorySlots);
        for (usize i = 0u; i < n; ++i) {
            blk[kOffInventoryIds + cat * kRetailInventorySlots + i] = static_cast<u8>(slots[i].item_id);
            blk[kOffInventoryCounts + cat * kRetailInventorySlots + i] = SaveValue<u8>(slots[i].count);
        }
    }
    for (usize i = 0u; i < std::min<usize>(state.inventory.vital_items.size(), kRetailVitalSlots); ++i) {
        blk[kOffVitalItems + i] = static_cast<u8>(state.inventory.vital_items[i]);
    }
    for (usize i = 0u; i < std::min<usize>(state.inventory.ability_stock.size(), kRetailAbilityStockSlots); ++i) {
        blk[kOffAbilityStock + i] = static_cast<u8>(state.inventory.ability_stock[i]);
    }

    blk[kOffMasterStreak] = state.master_battle_streak;
    std::memcpy(blk + kOffGeneCombos, state.recorded_gene_combos.data(), kRetailGeneComboBytes);
    ::core::StoreLe<u32>(blk + kOffFoundGenes, static_cast<u32>(state.unlocked_genes_mask));
    std::memcpy(blk + kOffMastersMet, state.masters_met.data(), kRetailMasterFlagBytes);
    std::memcpy(blk + kOffMastersApprenticed, state.masters_apprenticed.data(), kRetailMasterFlagBytes);

    // SaveSlotSummary at 0xCA0 (matches SAVE_BuildSlotImage in shop/00/menu_save_slots.c).
    u8* sum = blk + kOffSummary;
    if (!state.roster.empty()) {
        const auto& leader = state.roster[0u];
        const usize nlen = std::min<usize>(leader.name.size(), kNameBytes);
        for (usize i = 0u; i < nlen; ++i) sum[i] = static_cast<u8>(leader.name[i]);
        sum[kSummaryLevel] = SaveValue<u8>(leader.level);
        ::core::StoreLe<u32>(sum + kSummaryExp, SaveValue<u32>(leader.exp));
    }
    for (usize i = 0u; i < kPartySlots; ++i) {
        const u8 fid = blk[kOffParty + 2u + i];
        if (fid == kRei) {
            const u8 mode = static_cast<u8>(state.emi_loaded_character_index & kFormMask);
            if (mode != kAdult && mode != kAlternate) {
                sum[kSummaryParty + i] = kHiddenPortrait;
                continue;
            }
        }
        sum[kSummaryParty + i] = fid;
    }
    sum[kSummaryStyle] = state.window_style;
    sum[kSummaryClut] = state.window_clut;
    std::memcpy(sum + kSummaryClock, blk + kOffPlayClock, kClockBytes);
    sum[kSummaryEvent] = state.TestEventFlag(kSummaryEventFlag) ? 1u : 0u;

    out.checksum = ComputeRetailSaveChecksum(out.retail_block);
    ::core::StoreLe<u16>(blk + kRetailSaveChecksumOffset, out.checksum);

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

    for (usize i = 0u; i < kScriptBytes; ++i) out.script_vars[i] = blk[kOffScriptVars + i];
    out.area_id = ::core::LoadLe<u16>(blk + kOffAreaId);
    out.entry_facing = blk[kOffEntryFacing];
    out.entry_x_fixed = ::core::LoadLe<u32>(blk + kOffEntryX);
    out.entry_y_fixed = ::core::LoadLe<u32>(blk + kOffEntryY);
    out.window_style = blk[kOffWindowStyle];
    out.window_clut = blk[kOffWindowClut];

    out.roster.resize(kRetailCharacterSlots);
    for (usize c = 0u; c < kRetailCharacterSlots; ++c) {
        auto& rec = out.roster[c];
        const u8* src = blk + kOffCharacters + c * kCharRecordStride;
        rec.record_slot = static_cast<u32>(c);
        rec.name.clear();
        for (usize i = 0u; i < kNameBytes && src[i] != 0u; ++i) rec.name.push_back(static_cast<char>(src[i]));
        rec.character_id = src[kCharId];
        rec.level = src[kCharLevel];
        rec.party_flags = src[kCharPartyFlags];
        rec.exp = static_cast<i64>(::core::LoadLe<u32>(src + kCharExperience));
        rec.status = ::core::LoadLe<u16>(src + kCharStatus);
        rec.equip.weapon = src[kCharWeapon];
        rec.equip.shield = src[kCharShield];
        rec.equip.helmet = src[kCharHelmet];
        rec.equip.armor = src[kCharArmor];
        rec.equip.accessories = {src[kCharAccessoryA], src[kCharAccessoryB]};
        rec.hp = static_cast<i64>(::core::LoadLe<u16>(src + kCharHp));
        rec.ap = static_cast<i64>(::core::LoadLe<u16>(src + kCharAp));
        rec.willpower = src[kCharWillpower];
        rec.inoculations = src[kCharInoculations];
        rec.fatigue = src[kCharFatigue];
        rec.master_id = src[kCharMaster];
        ReadStatsBlock(src + kCharDerivedStats, rec.derived_stats);
        ReadStatsBlock(src + kCharBaseStats, rec.base_stats);

        const auto read_ab = [](const u8* in_ab, std::vector<u32>& dst) {
            dst.clear();
            for (usize i = 0u; i < kRetailAbilityGroupSlots; ++i) {
                if (in_ab[i] != 0u) dst.push_back(in_ab[i]);
            }
        };
        read_ab(src + kCharHealing, rec.abilities.healing);
        read_ab(src + kCharAssist, rec.abilities.assist);
        read_ab(src + kCharAttack, rec.abilities.attack);
        read_ab(src + kCharSkill, rec.abilities.skill);

        rec.master_enroll_level = src[kCharEnrollLevel];
        rec.master_mods.hp = MasterModifier(src[kCharMasterHp]);
        rec.master_mods.ap = MasterModifier(src[kCharMasterAp]);
        rec.master_mods.power = MasterModifier(src[kCharMasterPower]);
        rec.master_mods.defense = MasterModifier(src[kCharMasterDefense]);
        rec.master_mods.agility = MasterModifier(src[kCharMasterAgility]);
        rec.master_mods.intelligence = MasterModifier(src[kCharMasterIntelligence]);
    }

    std::memcpy(out.scene_event_flags.data(), blk + kOffEventFlags, kRetailEventFlagBytes);
    out.zenny = static_cast<i64>(::core::LoadLe<u32>(blk + kOffZenny));

    out.formation = blk[kOffParty + 0u];
    out.party_menu_flags = blk[kOffParty + 1u];
    out.field_order.clear();
    out.battle_order.clear();
    for (usize i = 0u; i < kPartySlots; ++i) {
        const u8 fid = blk[kOffParty + 2u + i];
        if (fid != kEmptySlot) out.field_order.push_back(fid);
        const u8 bid = blk[kOffParty + kBattleOrderOffset + i];
        if (bid != kEmptySlot) out.battle_order.push_back(bid);
    }

    for (usize w = 0u; w < kRetailLearnedAbilityWords; ++w) {
        out.learned_abilities_bits[w] = ::core::LoadLe<u32>(blk + kOffLearnedAbilities + w * sizeof(u32));
    }
    out.play_hours = blk[kOffPlayClock + 0u];
    out.play_minutes = blk[kOffPlayClock + 1u];
    out.play_seconds = blk[kOffPlayClock + 2u];
    out.play_frames = blk[kOffPlayClock + kClockFrame];
    out.emi_loaded_character_index = blk[kOffEmiLoadedChar];
    out.game_flags = blk[kOffGameFlags];
    out.battle_count = ::core::LoadLe<u32>(blk + kOffBattleCount);
    out.total_zenny_earned = static_cast<i64>(::core::LoadLe<u32>(blk + kOffTotalZenny));
    out.chests_opened = ::core::LoadLe<u32>(blk + kOffChestsOpened);
    out.search_spots_found = ::core::LoadLe<u32>(blk + kOffSearchSpots);
    out.fishing_sessions = ::core::LoadLe<u32>(blk + kOffFishingSessions);

    for (usize cat = 0u; cat < std::tuple_size_v<decltype(InventoryBag::categories)>; ++cat) {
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
    out.unlocked_genes_mask = static_cast<u64>(::core::LoadLe<u32>(blk + kOffFoundGenes));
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
    const usize tail_bytes = image.extended_sidecar.empty() ? 0u : (sizeof(u32) + image.extended_sidecar.size());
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
    frame[kCardBlockCount] = std::max(block_count, static_cast<u8>(total_size / kRetailSaveSlotPayloadSize));
    const usize title_len = std::min<usize>(title.size(), kCardTitleLimit);
    for (usize i = 0u; i < title_len; ++i) frame[kCardTitleStart + i] = static_cast<u8>(title[i]);

    // Retail 0x10B0 SaveData payload at [0x200..0x12AF].
    std::memcpy(frame.data() + kRetailSaveHeaderSize, image.retail_block.data(), kRetailSaveBlockSize);

    // Optional lossless modern sidecar in unused tail starting at 0x12B0.
    if (!image.extended_sidecar.empty()) {
        ::core::StoreLe<u32>(frame.data() + kSidecarTailOffset, static_cast<u32>(image.extended_sidecar.size()));
        std::memcpy(frame.data() + kSidecarTailOffset + sizeof(u32), image.extended_sidecar.data(),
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
    img.checksum = ::core::LoadLe<u16>(img.retail_block.data() + kRetailSaveChecksumOffset);

    if (frame_bytes.size() >= kSidecarTailOffset + 2 * sizeof(u32)) {
        const u32 sidecar_len = ::core::LoadLe<u32>(frame_bytes.data() + kSidecarTailOffset);
        if (sidecar_len >= 2 * sizeof(u32) && kSidecarTailOffset + sizeof(u32) + sidecar_len <= frame_bytes.size()) {
            const u32 magic = ::core::LoadLe<u32>(frame_bytes.data() + kSidecarTailOffset + sizeof(u32));
            if (magic == kSidecarMagic) {
                img.extended_sidecar.assign(
                    frame_bytes.begin() + static_cast<::core::isize>(kSidecarTailOffset + sizeof(u32)),
                    frame_bytes.begin() + static_cast<::core::isize>(kSidecarTailOffset + sizeof(u32) + sidecar_len));
            }
        }
    }
    return img;
}

} // namespace bof3::sim_party
