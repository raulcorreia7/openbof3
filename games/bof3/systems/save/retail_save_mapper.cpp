// [bof3:save-memcard] RetailSaveData <-> SaveGame mapper and MemoryCardFormat boundary.
#include <bof3/systems/save/memory_card.hpp>
#include <bof3/systems/save/world_snapshot.hpp>

#include <algorithm>
#include <cstring>

namespace bof3::save {
namespace {

constexpr usize kActivePartyLimit = 3u;
constexpr usize kRetailScriptVarCount = 4u;
constexpr usize kRetailMasterBitWords = 3u;
constexpr u32 kRetailMaxLevel = 0xFFu;
constexpr i64 kRetailMaxStackCount = 0xFF;
constexpr i64 kRetailMaxU16 = 0xFFFF;
constexpr i64 kRetailMaxU8 = 255;
constexpr i32 kRetailMaxFatigue = 255;
constexpr u64 kRetailU16Mask = 0xFFFFu;
constexpr u32 kRetailU8Mask = 0xFFu;
constexpr i64 kRetailMaxU32 = 0xFFFFFFFF;
constexpr u64 kRetailU32Mask = 0xFFFFFFFFu;
constexpr usize kEquipSlotArmor = 3u;
constexpr usize kEquipSlotAccessory0 = 4u;
constexpr usize kEquipSlotAccessory1 = 5u;
constexpr usize kRetailCharCount = 8u;
constexpr usize kRetailNameLen = 5u;
constexpr usize kRetailEquipSlots = 6u;
constexpr usize kRetailInvCats = 4u;
constexpr usize kRetailInvSlotsPerCat = 128u;

[[nodiscard]] RetailGameClock ExportClock(const PlayClock& t) noexcept {
    return {static_cast<u8>(std::min<u64>(t.hours, kRetailU8Mask)), t.minutes, t.seconds, t.thirtieths};
}

[[nodiscard]] PlayClock ImportClock(const RetailGameClock& t) noexcept {
    return {t.hours, t.minutes, t.seconds, t.thirtieths};
}

[[nodiscard]] Str DecodeRetailName(const u8 raw[kRetailNameLen]) {
    Str out;
    for (usize i = 0u; i < kRetailNameLen && raw[i] != 0u; ++i) {
        out.push_back(static_cast<char>(raw[i]));
    }
    return out;
}

void EncodeRetailName(StrView name, u8 dst[kRetailNameLen]) noexcept {
    std::memset(dst, 0, kRetailNameLen);
    const usize n = std::min(kRetailNameLen, name.size());
    std::memcpy(dst, name.data(), n);
}

[[nodiscard]] bool HasCharacter(const RetailCharacter& rc) noexcept {
    return rc.level > 0u || rc.name[0] != 0u || rc.hp > 0u;
}

void ImportRetailParty(const RetailSaveData& sd, SaveGame& game) {
    game.party.clear();
    const auto& order = sd.party.order[0];
    const bool ordered = order[0] != order[1] || order[1] != order[2];
    for (usize i = 0u; i < kRetailCharCount; ++i) {
        const auto& rc = sd.characters[i];
        if (!HasCharacter(rc)) continue;
        PartyMember pm{};
        pm.character_id = rc.character_id;
        pm.name = DecodeRetailName(rc.name);
        pm.joined = true;
        pm.active = ordered ? std::ranges::find(order, rc.character_id) != std::end(order) : i < kActivePartyLimit;
        pm.is_leader = ordered ? order[0] == rc.character_id : i == 0u;
        pm.level = rc.level;
        pm.exp = rc.exp;
        pm.hp = rc.hp;
        pm.max_hp = std::max<i64>(rc.stats.max_hp, 1);
        pm.ap = rc.ap;
        pm.max_ap = std::max<i64>(rc.stats.max_ap, 1);
        pm.power = rc.stats.power;
        pm.defense = rc.stats.defense;
        pm.agility = rc.stats.agility;
        pm.intelligence = rc.stats.intelligence;
        pm.willpower = rc.willpower;
        pm.status_mask = rc.status;
        pm.fatigue = rc.fatigue;
        pm.master_id = rc.master_id;
        pm.master_level = rc.master_level;
        pm.equip_slots = {rc.equip.weapon, rc.equip.shield,         rc.equip.helmet,
                          rc.equip.armor,  rc.equip.accessories[0], rc.equip.accessories[1]};
        for (const auto* group : {rc.abilities.healing, rc.abilities.assist, rc.abilities.attack, rc.abilities.skill}) {
            for (usize j = 0; j < std::size(rc.abilities.healing); ++j) {
                if (group[j] != 0u && group[j] != kRetailU8Mask) pm.learned_abilities.push_back(group[j]);
            }
        }
        game.party.push_back(std::move(pm));
    }
}

void ImportRetailInventory(const RetailSaveData& sd, Inventory& inv) {
    inv.zenny = sd.zenny;
    inv.stacks.clear();
    for (usize cat = 0u; cat < kRetailInvCats; ++cat) {
        for (usize slot = 0u; slot < kRetailInvSlotsPerCat; ++slot) {
            const u8 id = sd.inventory_ids[cat][slot];
            const u8 qty = sd.inventory_counts[cat][slot];
            if (id != 0u && qty != 0u) {
                inv.stacks.push_back(ItemStack{.item_id = id, .category = static_cast<u8>(cat), .quantity = qty});
            }
        }
    }
    inv.vital_items.clear();
    for (const u8 v : sd.vital_item_ids) {
        if (v != 0u) inv.vital_items.push_back(v);
    }
    inv.ability_stock.clear();
    for (const u8 a : sd.ability_stock) {
        if (a != 0u) inv.ability_stock.push_back(a);
    }
}

[[nodiscard]] SaveGame FromRetailSaveData(const RetailSaveData& sd, const Opt<ObsExtension>& obs) {
    SaveGame game{};
    game.hero_name = DecodeRetailName(sd.characters[0].name);
    if (game.hero_name.empty()) game.hero_name = "Ryu";
    game.retail_payload.resize(sizeof(sd));
    std::memcpy(game.retail_payload.data(), &sd, sizeof(sd));
    game.play_clock = ImportClock(sd.play_clock);
    game.celerity_timer = ImportClock(sd.celerity_timer);
    game.bonebreak_timer = ImportClock(sd.bonebreak_timer);
    game.config.message_speed = sd.message_speed;
    game.config.window_style = sd.window_style;
    game.config.window_clut = sd.window_clut;
    game.config.mono_sound = sd.snd_mono != 0u;
    game.config.autorun = sd.auto_run != 0u;

    std::memcpy(game.flags.scenario_rows.data(), sd.scene_flag_rows, sizeof(sd.scene_flag_rows));
    std::memcpy(game.flags.event_flags.data(), sd.scene_event_flags, sizeof(sd.scene_event_flags));
    std::memcpy(game.flags.chest_flags.data(), sd.chest_flags, sizeof(sd.chest_flags));
    std::memcpy(game.flags.search_spot_flags.data(), sd.search_spot_flags, sizeof(sd.search_spot_flags));
    std::memcpy(game.flags.encountered_enemies.data(), sd.encountered_enemies, sizeof(sd.encountered_enemies));
    std::memcpy(game.flags.identified_enemies.data(), sd.identified_enemies, sizeof(sd.identified_enemies));
    std::memcpy(game.flags.learned_abilities.data(), sd.learned_abilities, sizeof(sd.learned_abilities));
    game.flags.found_genes = sd.found_genes;
    game.flags.masters_met.assign(std::begin(sd.masters_met), std::end(sd.masters_met));
    game.flags.masters_apprenticed.assign(std::begin(sd.masters_apprenticed), std::end(sd.masters_apprenticed));

    game.progression.battle_count = sd.battle_count;
    game.progression.total_zenny_earned = sd.total_zenny_earned;
    game.progression.chests_opened = sd.chests_opened;
    game.progression.search_spots_found = sd.search_spots_found;
    game.progression.fishing_sessions = sd.fishing_sessions;
    game.progression.fishing_rank = sd.fishing_rank;
    game.progression.master_battle_streak = sd.master_battle_streak;
    game.progression.fairy_count = sd.fairy_count;
    game.progression.fairy_culture = sd.fairy_culture;
    game.progression.fairy_job_progress = sd.fairy_job_progress;
    game.progression.desert = {.clock = sd.desert.clock, .days = sd.desert.days, .reserve = sd.desert.reserve};

    game.field.area_id = sd.area_id;
    game.field.player_x_fixed = static_cast<i32>(sd.entry_x);
    // The disc calls the second ground axis Y. Native Y is elevation.
    game.field.player_z_fixed = static_cast<i32>(sd.entry_y);
    game.field.player_facing = sd.entry_facing;
    game.field.return_area_id = sd.return_point.area_id;
    game.field.return_x_fixed = static_cast<i32>(sd.return_point.x);
    game.field.return_y_fixed = static_cast<i32>(sd.return_point.y);
    game.field.return_pending = sd.return_point.pending;
    game.return_facing = sd.return_point.facing;

    game.vm.scenario_id = sd.scene_state[0];
    game.progression.chapter = game.vm.scenario_id;
    game.vm.scene_substep = sd.scene_state[5];
    game.vm.scene_step = sd.scene_step;
    game.vm.scene_event_timer = sd.scene_event_timer;
    for (usize i = 0u; i < kRetailScriptVarCount; ++i) game.vm.script_vars[i] = sd.script_vars[i];

    ImportRetailParty(sd, game);
    ImportRetailInventory(sd, game.inventory);

    if (obs) {
        if (!obs->area_slug.empty()) game.field.area_slug = obs->area_slug;
        if (!obs->hero_full_name.empty()) game.hero_name = obs->hero_full_name;
        game.rng.sideband_seed = obs->sideband_rng_seed;
    }
    return game;
}

void ExportRetailParty(const SaveGame& game, RetailSaveData& sd, const Opt<SaveGame>& original) noexcept {
    const usize count = std::min(kRetailCharCount, game.party.size());
    // Character records and field/battle order are independent on a retail card.
    // Stat changes must not compact the record array or merge the two orders.
    const bool same_roster = original && std::ranges::equal(game.party, original->party, {}, &PartyMember::character_id,
                                                            &PartyMember::character_id);
    const bool same_order =
        same_roster && std::ranges::equal(game.party, original->party, [](const auto& a, const auto& b) {
            return a.active == b.active && a.is_leader == b.is_leader;
        });
    if (!same_roster) std::ranges::fill(sd.characters, RetailCharacter{});
    if (!same_order) {
        for (auto& row : sd.party.order) std::ranges::fill(row, 0xFFu);
    }
    usize active = 0u;
    usize slot = 0u;
    for (usize i = 0u; i < count; ++i) {
        const auto& pm = game.party[i];
        const PartyMember* prior = same_roster ? &original->party[i] : nullptr;
        if (prior) {
            while (slot < kRetailCharCount && !HasCharacter(sd.characters[slot])) ++slot;
            if (slot == kRetailCharCount) break;
        }
        auto& rc = sd.characters[slot++];
        if (!same_order && pm.active && active < kActivePartyLimit) {
            for (auto& row : sd.party.order) row[active] = static_cast<u8>(pm.character_id);
            ++active;
        }
        if (prior && pm == *prior) continue;
        if (!prior || pm.name != prior->name) EncodeRetailName(pm.name, rc.name);
        rc.character_id = static_cast<u8>(pm.character_id);
        rc.level = static_cast<u8>(std::min<u32>(pm.level, kRetailMaxLevel));
        rc.exp = static_cast<u32>(pm.exp);
        rc.hp = ::core::ClampTo<u16>(pm.hp, i64{0}, i64{kRetailMaxU16});
        if (!prior || pm.max_hp != prior->max_hp)
            rc.stats.max_hp = ::core::ClampTo<u16>(pm.max_hp, i64{1}, i64{kRetailMaxU16});
        rc.ap = ::core::ClampTo<u16>(pm.ap, i64{0}, i64{kRetailMaxU16});
        if (!prior || pm.max_ap != prior->max_ap)
            rc.stats.max_ap = ::core::ClampTo<u16>(pm.max_ap, i64{1}, i64{kRetailMaxU16});
        rc.stats.power = ::core::ClampTo<u16>(pm.power, i64{0}, i64{kRetailMaxU16});
        rc.stats.defense = ::core::ClampTo<u16>(pm.defense, i64{0}, i64{kRetailMaxU16});
        rc.stats.agility = ::core::ClampTo<u16>(pm.agility, i64{0}, i64{kRetailMaxU16});
        rc.stats.intelligence = ::core::ClampTo<u16>(pm.intelligence, i64{0}, i64{kRetailMaxU16});
        rc.willpower = ::core::ClampTo<u8>(pm.willpower, i64{0}, i64{kRetailMaxU8});
        rc.status = static_cast<u16>(pm.status_mask & kRetailU16Mask);
        rc.fatigue = ::core::ClampTo<u8>(pm.fatigue, i32{0}, i32{kRetailMaxFatigue});
        rc.master_id = static_cast<u8>(pm.master_id);
        rc.master_level = static_cast<u8>(std::min(pm.master_level, kRetailU8Mask));
        if (!prior) rc.base = rc.stats;
        if (!prior || pm.learned_abilities != prior->learned_abilities) {
            rc.abilities = {};
            usize ability = 0u;
            for (auto* group : {rc.abilities.healing, rc.abilities.assist, rc.abilities.attack, rc.abilities.skill}) {
                for (usize j = 0; j < std::size(rc.abilities.healing) && ability < pm.learned_abilities.size(); ++j) {
                    group[j] = static_cast<u8>(pm.learned_abilities[ability++]);
                }
            }
        }
        if (pm.equip_slots.size() >= kRetailEquipSlots) {
            rc.equip.weapon = static_cast<u8>(pm.equip_slots[0]);
            rc.equip.shield = static_cast<u8>(pm.equip_slots[1]);
            rc.equip.helmet = static_cast<u8>(pm.equip_slots[2]);
            rc.equip.armor = static_cast<u8>(pm.equip_slots[kEquipSlotArmor]);
            rc.equip.accessories[0] = static_cast<u8>(pm.equip_slots[kEquipSlotAccessory0]);
            rc.equip.accessories[1] = static_cast<u8>(pm.equip_slots[kEquipSlotAccessory1]);
        }
    }
    if (count == 0u) EncodeRetailName(game.hero_name, sd.characters[0].name);
}

void ExportRetailInventory(const Inventory& inv, RetailSaveData& sd) noexcept {
    sd.zenny = ::core::ClampTo<u32>(inv.zenny, i64{0}, i64{kRetailMaxU32});
    std::array<usize, kRetailInvCats> next_slot{};
    for (const auto& st : inv.stacks) {
        if (st.category >= kRetailInvCats || st.quantity <= 0) continue;
        usize& slot = next_slot[st.category];
        if (slot >= kRetailInvSlotsPerCat) continue;
        sd.inventory_ids[st.category][slot] = static_cast<u8>(st.item_id & kRetailU8Mask);
        sd.inventory_counts[st.category][slot] = static_cast<u8>(std::min(st.quantity, kRetailMaxStackCount));
        ++slot;
    }
    const usize vcount = std::min(inv.vital_items.size(), sizeof(sd.vital_item_ids));
    for (usize i = 0u; i < vcount; ++i) sd.vital_item_ids[i] = static_cast<u8>(inv.vital_items[i] & kRetailU8Mask);
    const usize acount = std::min(inv.ability_stock.size(), sizeof(sd.ability_stock));
    for (usize i = 0u; i < acount; ++i) sd.ability_stock[i] = static_cast<u8>(inv.ability_stock[i] & kRetailU8Mask);
}

[[nodiscard]] RetailSaveData ToRetailSaveData(const SaveGame& game) {
    RetailSaveData sd{};
    Opt<SaveGame> original;
    if (game.retail_payload.size() == sizeof(sd)) {
        std::memcpy(&sd, game.retail_payload.data(), sizeof(sd));
        if (VerifyRetailSaveChecksum(sd))
            original = FromRetailSaveData(sd, std::nullopt);
        else
            sd = {};
    }
    sd.play_clock = ExportClock(game.play_clock);
    sd.celerity_timer = ExportClock(game.celerity_timer);
    sd.bonebreak_timer = ExportClock(game.bonebreak_timer);
    sd.message_speed = game.config.message_speed;
    sd.window_style = game.config.window_style;
    sd.window_clut = game.config.window_clut;
    if ((sd.snd_mono != 0u) != game.config.mono_sound) sd.snd_mono = game.config.mono_sound ? 1u : 0u;
    if ((sd.auto_run != 0u) != game.config.autorun) sd.auto_run = game.config.autorun ? 1u : 0u;

    std::memcpy(sd.scene_flag_rows, game.flags.scenario_rows.data(), sizeof(sd.scene_flag_rows));
    std::memcpy(sd.scene_event_flags, game.flags.event_flags.data(), sizeof(sd.scene_event_flags));
    std::memcpy(sd.chest_flags, game.flags.chest_flags.data(), sizeof(sd.chest_flags));
    std::memcpy(sd.search_spot_flags, game.flags.search_spot_flags.data(), sizeof(sd.search_spot_flags));
    std::memcpy(sd.encountered_enemies, game.flags.encountered_enemies.data(), sizeof(sd.encountered_enemies));
    std::memcpy(sd.identified_enemies, game.flags.identified_enemies.data(), sizeof(sd.identified_enemies));
    std::memcpy(sd.learned_abilities, game.flags.learned_abilities.data(), sizeof(sd.learned_abilities));
    sd.found_genes = game.flags.found_genes;
    for (usize i = 0u; i < std::min<usize>(kRetailMasterBitWords, game.flags.masters_met.size()); ++i) {
        sd.masters_met[i] = game.flags.masters_met[i];
    }
    for (usize i = 0u; i < std::min<usize>(kRetailMasterBitWords, game.flags.masters_apprenticed.size()); ++i) {
        sd.masters_apprenticed[i] = game.flags.masters_apprenticed[i];
    }

    sd.battle_count = game.progression.battle_count;
    sd.total_zenny_earned = game.progression.total_zenny_earned;
    sd.chests_opened = game.progression.chests_opened;
    sd.search_spots_found = game.progression.search_spots_found;
    sd.fishing_sessions = game.progression.fishing_sessions;
    sd.fishing_rank = game.progression.fishing_rank;
    sd.master_battle_streak = game.progression.master_battle_streak;
    sd.fairy_count = game.progression.fairy_count;
    sd.fairy_culture = game.progression.fairy_culture;
    sd.fairy_job_progress = game.progression.fairy_job_progress;
    sd.desert = {.clock = game.progression.desert.clock,
                 .days = game.progression.desert.days,
                 .reserve = game.progression.desert.reserve};

    sd.area_id = static_cast<u16>(game.field.area_id);
    sd.entry_x = static_cast<u32>(game.field.player_x_fixed);
    sd.entry_y = static_cast<u32>(game.field.player_z_fixed);
    sd.entry_facing = game.field.player_facing;
    sd.return_point.area_id = static_cast<u16>(game.field.return_area_id);
    sd.return_point.x = static_cast<u32>(game.field.return_x_fixed);
    sd.return_point.y = static_cast<u32>(game.field.return_y_fixed);
    sd.return_point.pending = game.field.return_pending;
    sd.return_point.facing = game.return_facing;

    sd.scene_state[0] = static_cast<u8>(game.vm.scenario_id);
    if (!original || game.vm.scene_step != original->vm.scene_step) sd.scene_state[4] = game.vm.scene_step;
    sd.scene_state[5] = game.vm.scene_substep;
    sd.scene_step = game.vm.scene_step;
    sd.scene_event_timer = game.vm.scene_event_timer;
    for (usize i = 0u; i < kRetailScriptVarCount; ++i) {
        sd.script_vars[i] = static_cast<u8>(static_cast<u32>(game.vm.script_vars[i]) & kRetailU8Mask);
    }

    // Keep sparse inventory positions, inactive character records and opaque script bytes
    // when a native edit affects only another part of an imported save.
    if (!original || game.party != original->party) {
        ExportRetailParty(game, sd, original);
    }
    if (!original || game.inventory.stacks != original->inventory.stacks ||
        game.inventory.ability_stock != original->inventory.ability_stock ||
        game.inventory.vital_items != original->inventory.vital_items) {
        std::memset(sd.inventory_ids, 0, sizeof(sd.inventory_ids));
        std::memset(sd.inventory_counts, 0, sizeof(sd.inventory_counts));
        std::memset(sd.vital_item_ids, 0, sizeof(sd.vital_item_ids));
        std::memset(sd.ability_stock, 0, sizeof(sd.ability_stock));
        ExportRetailInventory(game.inventory, sd);
    } else {
        sd.zenny = ::core::ClampTo<u32>(game.inventory.zenny, i64{0}, kRetailMaxU32);
    }
    if (!original || std::memcmp(&sd, game.retail_payload.data(), sizeof(sd)) != 0) FinalizeRetailSaveData(sd);
    return sd;
}

} // namespace

Expected<SaveGame, SaveError> MemoryCardFormat::ImportMemoryCard(ByteSpan mcr_bytes, u32 slot_1_based) {
    if (mcr_bytes.size() != kPs1MemCardSize || !ValidateMemoryCard(mcr_bytes)) {
        return std::unexpected(SaveError::InvalidMagic);
    }
    if (slot_1_based != 0u) {
        const auto decoded = ReadRetailSaveFromCard(mcr_bytes, slot_1_based);
        if (!decoded) return std::unexpected(SaveError::SlotNotFound);
        return FromRetailSaveData(decoded->data, decoded->obs);
    }
    for (u32 slot = 1u; slot <= kPs1MemCardSlotCount; ++slot) {
        const auto decoded = ReadRetailSaveFromCard(mcr_bytes, slot);
        if (decoded) return FromRetailSaveData(decoded->data, decoded->obs);
    }
    return std::unexpected(SaveError::SlotNotFound);
}

Expected<std::vector<byte>, SaveError> MemoryCardFormat::ExportMemoryCard(const SaveGame& game, u32 slot_1_based,
                                                                          StrView title) {
    auto card = MakeBlankMemoryCard();
    const RetailSaveData sd = ToRetailSaveData(game);
    ObsExtension obs{};
    obs.version = kObsExtensionVersion;
    obs.sideband_rng_seed = static_cast<u32>(game.rng.sideband_seed & kRetailU32Mask);
    obs.area_slug = game.field.area_slug;
    obs.hero_full_name = game.hero_name;

    const auto written = WriteRetailSaveToCard(card, slot_1_based, sd, title, &obs);
    if (!written) return std::unexpected(SaveError::Malformed);
    return card;
}

Expected<SaveGame, SaveError> MemoryCardFormat::ImportPs1Block(ByteSpan block_bytes) {
    if (block_bytes.size() == kRetailSaveBlockSize) {
        RetailSaveData sd{};
        std::memcpy(&sd, block_bytes.data(), kRetailSaveBlockSize);
        if (!VerifyRetailSaveChecksum(sd)) return std::unexpected(SaveError::ChecksumMismatch);
        return FromRetailSaveData(sd, std::nullopt);
    }
    const auto decoded = DecodePs1SaveBlock(block_bytes);
    if (!decoded) {
        return std::unexpected(decoded.error() == RetailSaveError::ChecksumMismatch ? SaveError::ChecksumMismatch
                                                                                    : SaveError::Malformed);
    }
    return FromRetailSaveData(decoded->data, decoded->obs);
}

Expected<std::vector<byte>, SaveError> MemoryCardFormat::ExportRawPs1Block(const SaveGame& game) {
    const RetailSaveData sd = ToRetailSaveData(game);
    std::vector<byte> out(kRetailSaveBlockSize);
    std::memcpy(out.data(), &sd, kRetailSaveBlockSize);
    return out;
}

} // namespace bof3::save
