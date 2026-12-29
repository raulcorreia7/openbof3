// [bof3:save-game] ArchiveFormat facade, magic-sniffing Save/Load, and runtime SaveGame capture/restore bridges.
#include <bof3/assets/schema/content.hpp>
#include <bof3/systems/core/flag_bank.hpp>
#include <bof3/systems/core/scenario_state.hpp>
#include <bof3/systems/field/camp_menu.hpp>
#include <bof3/systems/party/party.hpp>
#include <bof3/systems/save/world_snapshot.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <format>

namespace bof3::save {
namespace {

constexpr usize kPs1RawBlockSize = 0x10B0u;
constexpr usize kPs1MemCardSizeBytes = 128u * 1024u;
constexpr usize kPs1SaveFileBytes = 0x12B0u;
constexpr usize kPs1CardBlockBytes = 8192u;
constexpr u64 kMsPerHour = 3600000u;
constexpr u64 kMsPerMinute = 60000u;
constexpr u64 kMsPerSecond = 1000u;
constexpr u8 kNoMasterSentinel = 0xFFu;
constexpr u32 kMaxMasterLevelByte = 0xFFu;
constexpr u64 kMaxSnapshotHours = 99u;
constexpr f64 kDefaultRestoreAccuracyPct = 100.0;

[[nodiscard]] SaveError MapArchiveError(io::SaveArchiveError err) noexcept {
    switch (err) {
    case io::SaveArchiveError::InvalidMagic:
        return SaveError::InvalidMagic;
    case io::SaveArchiveError::UnsupportedSchema:
        return SaveError::UnsupportedVersion;
    case io::SaveArchiveError::Truncated:
        return SaveError::Truncated;
    case io::SaveArchiveError::ChecksumMismatch:
        return SaveError::ChecksumMismatch;
    default:
        return SaveError::Malformed;
    }
}

[[nodiscard]] bool LooksLikeJson(ByteSpan bytes) noexcept {
    for (const byte b : bytes) {
        const u8 ch = static_cast<u8>(b);
        if (std::isspace(ch) != 0) continue;
        return ch == '{';
    }
    return false;
}

[[nodiscard]] bool HasMagicPrefix(ByteSpan bytes, StrView tag) noexcept {
    return bytes.size() >= tag.size() && std::memcmp(bytes.data(), tag.data(), tag.size()) == 0;
}

[[nodiscard]] Str ReadCharacterName(const CharacterIdentity& id) {
    const void* nul = std::memchr(id.name.data(), '\0', id.name.size());
    const usize raw_len =
        nul != nullptr ? static_cast<usize>(static_cast<const char*>(nul) - id.name.data()) : id.name.size();
    const usize len = std::min<usize>(CharacterIdentity::kNameCapacity, raw_len);
    return len > 0u ? Str{id.name.data(), len} : Str{"Ryu"};
}

void WriteCharacterName(CharacterIdentity& id, StrView name) noexcept {
    id.name.fill('\0');
    const usize n = std::min<usize>(name.size(), CharacterIdentity::kNameCapacity - 1u);
    if (n > 0u) std::memcpy(id.name.data(), name.data(), n);
}

[[nodiscard]] const Item* FindEquipCatalogItem(const GameContent* content, u32 item_id) noexcept {
    if (content == nullptr || item_id == 0u) return nullptr;
    for (const auto& it : content->items) {
        if (it.id == item_id && it.category != 0u) return &it;
    }
    return nullptr;
}

} // namespace

Expected<void, SaveError> ArchiveFormat::SaveToSlot(io::ISaveSlotStore& store, StrView slot_id, const SaveGame& game,
                                                    StrView title) {
    const auto raw = SerializeSaveGame(game);
    auto compressed = io::ZstdCompress(ByteSpan{raw});
    if (!compressed) return std::unexpected(SaveError::CompressionError);

    io::SaveSlotRecord rec{};
    rec.id = std::string{slot_id};
    rec.title = std::string{title};
    rec.format_version = kWorldSnapshotVersion;
    rec.playtime_ms = static_cast<u64>(game.play_clock.hours) * kMsPerHour +
                      static_cast<u64>(game.play_clock.minutes) * kMsPerMinute +
                      static_cast<u64>(game.play_clock.seconds) * kMsPerSecond;
    rec.payload = std::move(*compressed);
    const auto saved = store.SaveSlot(std::move(rec));
    if (!saved) return std::unexpected(MapArchiveError(saved.error()));
    return {};
}

Expected<SaveGame, SaveError> ArchiveFormat::LoadFromSlot(const io::ISaveSlotStore& store, StrView slot_id) {
    const auto rec = store.LoadSlot(slot_id);
    if (!rec) return std::unexpected(SaveError::SlotNotFound);
    auto decompressed = io::ZstdDecompress(ByteSpan{rec->payload});
    if (!decompressed) return std::unexpected(SaveError::CompressionError);
    if (decompressed->size() > kMaxWorldSnapshotBytes) return std::unexpected(SaveError::Malformed);
    return DeserializeSaveGame(ByteSpan{*decompressed});
}

Expected<std::vector<byte>, SaveError> ArchiveFormat::Encode(const SaveGame& game, StrView slot_id, StrView title) {
    io::MemorySaveSlotStore store{"bof3"};
    const auto saved = SaveToSlot(store, slot_id, game, title);
    if (!saved) return std::unexpected(saved.error());
    auto encoded = io::EncodeSaveArchive(store.ExportArchive());
    if (!encoded) return std::unexpected(MapArchiveError(encoded.error()));
    return *encoded;
}

Expected<SaveGame, SaveError> ArchiveFormat::Decode(ByteSpan archive_bytes, StrView slot_id) {
    auto archive = io::DecodeSaveArchive(archive_bytes);
    if (!archive) return std::unexpected(MapArchiveError(archive.error()));
    if (archive->slots.empty()) return std::unexpected(SaveError::SlotNotFound);

    const io::SaveSlotRecord* target = slot_id.empty() ? &archive->slots.front() : archive->FindSlot(slot_id);
    if (target == nullptr) return std::unexpected(SaveError::SlotNotFound);

    auto decompressed = io::ZstdDecompress(ByteSpan{target->payload});
    if (!decompressed) return std::unexpected(SaveError::CompressionError);
    if (decompressed->size() > kMaxWorldSnapshotBytes) return std::unexpected(SaveError::Malformed);
    return DeserializeSaveGame(ByteSpan{*decompressed});
}

Expected<std::vector<byte>, SaveError> Save(const SaveGame& game, Format format) {
    switch (format) {
    case Format::Binary:
        return SerializeSaveGame(game);
    case Format::Archive:
        return ArchiveFormat::Encode(game);
    case Format::Json: {
        const Str json = ToJSON(game);
        std::vector<byte> out(json.size());
        if (!json.empty()) std::memcpy(out.data(), json.data(), json.size());
        return out;
    }
    case Format::MemoryCard:
        return MemoryCardFormat::ExportMemoryCard(game);
    case Format::RawPs1Block:
        return MemoryCardFormat::ExportRawPs1Block(game);
    }
    return std::unexpected(SaveError::Malformed);
}

Expected<SaveGame, SaveError> Load(ByteSpan bytes) {
    if (HasMagicPrefix(bytes, "OBSV")) return ArchiveFormat::Decode(bytes);
    if (HasMagicPrefix(bytes, "OBWS")) return DeserializeSaveGame(bytes);
    if (LooksLikeJson(bytes)) {
        return FromJSON(StrView{reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    }
    if (bytes.size() == kPs1MemCardSizeBytes && HasMagicPrefix(bytes, "MC")) {
        return MemoryCardFormat::ImportMemoryCard(bytes);
    }
    const bool is_sc_block =
        (bytes.size() == kPs1CardBlockBytes || bytes.size() == kPs1SaveFileBytes) && HasMagicPrefix(bytes, "SC");
    if (is_sc_block || bytes.size() == kPs1RawBlockSize) {
        return MemoryCardFormat::ImportPs1Block(bytes);
    }
    return std::unexpected(SaveError::InvalidMagic);
}

PartyMember CapturePartyMember(const party::Character& ch, bool is_leader, bool is_active) {
    PartyMember pm{};
    pm.character_id = ch.identity.character_id;
    pm.name = ReadCharacterName(ch.identity);
    pm.age_stage = ch.identity.age_stage;
    pm.joined = ch.identity.joined;
    pm.active = is_active;
    pm.is_leader = is_leader;
    pm.level = static_cast<u32>(std::max<i64>(1, ch.base.level));
    pm.exp = static_cast<u64>(std::max<i64>(0, ch.progression.total_exp));
    pm.hp = ch.vitals.hp;
    pm.max_hp = ch.base.max_hp;
    pm.ap = ch.vitals.ap;
    pm.max_ap = ch.base.max_ap;
    pm.power = ch.base.power;
    pm.defense = ch.base.defense;
    pm.agility = ch.base.agility;
    pm.intelligence = ch.base.intelligence;
    pm.willpower = ch.condition.willpower;
    pm.status_mask = ch.ailments.mask | ch.condition.status_mask;
    pm.fatigue = ch.condition.fatigue;
    pm.master_id = kNoMasterSentinel;
    pm.master_special_reward_claimed = ch.apprenticeship.special_reward_claimed;
    if (ch.apprenticeship.current_master.has_value()) {
        pm.master_id = static_cast<u8>(*ch.apprenticeship.current_master);
        pm.master_level = static_cast<u8>(std::min<u32>(ch.apprenticeship.levels_under_master, kMaxMasterLevelByte));
    }
    pm.equip_slots.reserve(party::kRetailEquipSlotCount);
    for (const u32 eq_id : ch.equipment.slots) pm.equip_slots.push_back(static_cast<u16>(eq_id));
    for (const u32 sid : ch.progression.learned_abilities) pm.learned_abilities.push_back(static_cast<u16>(sid));
    for (const u32 sid : ch.progression.learned_enemy_skills) pm.learned_enemy_skills.push_back(static_cast<u16>(sid));
    for (const u32 gid : ch.dragon_form.genes) pm.spliced_genes.push_back(static_cast<u16>(gid));
    pm.dragon_transformed = ch.active_dragon.active || ch.dragon_form.active;
    pm.dragon_form_id =
        ch.active_dragon.active ? static_cast<u16>(ch.active_dragon.form) : static_cast<u16>(ch.dragon_form.form_id);
    return pm;
}

CharacterId RestorePartyMember(const PartyMember& pm, party::PartyRoster& roster, party::Inventory& inventory,
                               const GameContent* content, usize slot) {
    party::Character ch{};
    ch.identity.character_id = pm.character_id;
    ch.identity.age_stage = pm.age_stage;
    ch.identity.joined = pm.joined;
    WriteCharacterName(ch.identity, pm.name);
    ch.combatant.is_ally = true;
    ch.combatant.slot = static_cast<u32>(slot);
    ch.vitals = party::Vitals{.hp = pm.hp, .ap = pm.ap};

    ch.base.level = static_cast<i64>(pm.level);
    ch.base.max_hp = pm.max_hp;
    ch.base.max_ap = pm.max_ap;
    ch.base.power = pm.power;
    ch.base.defense = pm.defense;
    ch.base.agility = pm.agility;
    ch.base.intelligence = pm.intelligence;
    ch.stats.level = ch.base.level;
    ch.stats.max_hp = ch.base.max_hp;
    ch.stats.max_ap = ch.base.max_ap;
    ch.stats.power = ch.base.power;
    ch.stats.defense = ch.base.defense;
    ch.stats.agility = ch.base.agility;
    ch.stats.intelligence = ch.base.intelligence;
    ch.stats.accuracy = kDefaultRestoreAccuracyPct;

    ch.progression.level = static_cast<i64>(pm.level);
    ch.progression.total_exp = static_cast<i64>(pm.exp);
    for (const u16 sid : pm.learned_abilities) ch.progression.learned_abilities.push_back(sid);
    for (const u16 sid : pm.learned_enemy_skills) ch.progression.learned_enemy_skills.push_back(sid);

    ch.ailments.mask = pm.status_mask;
    ch.condition.status_mask = pm.status_mask;
    ch.condition.fatigue = pm.fatigue;
    ch.condition.willpower = pm.willpower;
    ch.condition.joined = pm.joined;
    ch.apprenticeship.special_reward_claimed = pm.master_special_reward_claimed;
    if (pm.master_id < party::kMasterCount) {
        ch.apprenticeship.current_master = static_cast<party::MasterId>(pm.master_id);
        ch.apprenticeship.levels_under_master = pm.master_level;
    }
    for (const u16 gid : pm.spliced_genes) ch.dragon_form.genes.push_back(gid);
    if (pm.dragon_transformed) {
        ch.active_dragon.active = true;
        ch.active_dragon.form = static_cast<party::DragonSpliceId>(pm.dragon_form_id);
        ch.dragon_form.active = true;
        ch.dragon_form.form_id = pm.dragon_form_id;
    }
    ch.dirty_stats = true;

    const CharacterId id = roster.CreateCharacter(std::move(ch));
    if (auto* stored = roster.Find(id)) {
        for (usize s = 0u; s < pm.equip_slots.size() && s < party::kRetailEquipSlotCount; ++s) {
            const u32 eq_id = pm.equip_slots[s];
            stored->equipment.slots[s] = eq_id;
            if (const Item* item = FindEquipCatalogItem(content, eq_id); item != nullptr) {
                (void)menu::CampMenu::EquipItem(roster, id, inventory, *item, static_cast<menu::EquipSlot>(s), 0u,
                                                content);
            }
        }
    }
    (void)roster.AddMember(id, pm.active);
    if (pm.is_leader) (void)roster.SetLeader(id);
    return id;
}

void CapturePartyRoster(const party::PartyRoster& roster, SaveGame& out_game) {
    out_game.party.clear();
    out_game.party.reserve(roster.TotalCount());
    for (const CharacterId id : roster.active_members) {
        if (const auto* ch = roster.Find(id)) {
            out_game.party.push_back(CapturePartyMember(*ch, id == roster.leader, true));
        }
    }
    for (const CharacterId id : roster.reserve_members) {
        if (const auto* ch = roster.Find(id)) {
            out_game.party.push_back(CapturePartyMember(*ch, false, false));
        }
    }
}

void RestorePartyRoster(const SaveGame& game, party::PartyRoster& out_roster, party::Inventory& out_inventory,
                        const GameContent* content) {
    party::PartyRoster tmp_roster{};
    party::Inventory tmp_inventory = out_inventory;
    for (usize i = 0u; i < game.party.size(); ++i) {
        (void)RestorePartyMember(game.party[i], tmp_roster, tmp_inventory, content, i);
    }
    (void)tmp_roster.ResolveAllDirtyStats();
    out_roster = std::move(tmp_roster);
    out_inventory = std::move(tmp_inventory);
}

void CaptureInventory(const party::Inventory& inventory, const GameContent* content, SaveGame& out_game) {
    out_game.inventory.zenny = inventory.currency;
    out_game.inventory.stacks.clear();
    if (content == nullptr) return;
    for (const auto& st : inventory.stacks) {
        if (st.quantity <= 0) continue;
        for (const auto& it : content->items) {
            const ::core::StrID drop_id(std::format("item.{}.{}", it.category, it.id));
            if (st.item_id == drop_id || st.item_id == ::core::StrID(it.name)) {
                out_game.inventory.stacks.push_back(ItemStack{
                    .item_id = static_cast<u16>(it.id),
                    .category = static_cast<u8>(it.category),
                    .quantity = static_cast<i32>(st.quantity),
                });
                break;
            }
        }
    }
}

void RestoreInventory(const SaveGame& game, party::Inventory& out_inventory) {
    party::Inventory tmp_inventory = out_inventory;
    tmp_inventory.currency = game.inventory.zenny;
    tmp_inventory.stacks.clear();
    for (const auto& st : game.inventory.stacks) {
        if (st.quantity <= 0) continue;
        const ::core::StrID key(std::format("item.{}.{}", st.category, st.item_id));
        (void)party::AddStack(tmp_inventory, key, st.quantity);
    }
    out_inventory = std::move(tmp_inventory);
}

void CaptureFlagsAndClock(const bof3::core::Flags& flags, const bof3::core::PlayClock::State& clock,
                          const ScenarioState* scenario, SaveGame& out_game) {
    out_game.flags.extended_flags = flags.Bits();
    out_game.play_clock = PlayClock{
        .hours = static_cast<u8>(std::min<u64>(clock.play_clock.hours, kMaxSnapshotHours)),
        .minutes = clock.play_clock.minutes,
        .seconds = clock.play_clock.seconds,
        .thirtieths = clock.play_clock.thirtieths,
    };
    if (scenario != nullptr) {
        constexpr u32 kByteMask = 0xFFu;
        out_game.vm.scenario_id = static_cast<u16>(std::max(0, scenario->scenario_id));
        out_game.vm.scene_step = static_cast<u8>(static_cast<u32>(std::max(0, scenario->step)) & kByteMask);
        out_game.vm.scene_substep = static_cast<u8>(scenario->sub_step & kByteMask);
        out_game.vm.scene_event_timer = static_cast<u16>(scenario->timer);
        for (usize i = 0u; i < out_game.vm.script_vars.size() && i < scenario->variables.size(); ++i) {
            out_game.vm.script_vars[i] = scenario->variables[i];
        }
    }
}

void RestoreFlagsAndClock(const SaveGame& game, bof3::core::Flags& out_flags, bof3::core::PlayClock::State& out_clock,
                          ScenarioState* out_scenario) {
    bof3::core::Flags tmp_flags = out_flags;
    tmp_flags.ClearAll();
    for (const usize bit : game.flags.extended_flags) {
        tmp_flags.Set(static_cast<u32>(bit));
    }
    bof3::core::PlayClock::State tmp_clock = out_clock;
    tmp_clock.play_clock = bof3::core::PlayClock::Time{
        .hours = game.play_clock.hours,
        .minutes = game.play_clock.minutes,
        .seconds = game.play_clock.seconds,
        .thirtieths = game.play_clock.thirtieths,
    };
    if (out_scenario != nullptr) {
        ScenarioState tmp_scenario = *out_scenario;
        tmp_scenario.scenario_id = static_cast<i32>(game.vm.scenario_id);
        tmp_scenario.step = static_cast<i32>(game.vm.scene_step);
        tmp_scenario.sub_step = game.vm.scene_substep;
        tmp_scenario.timer = game.vm.scene_event_timer;
        if (tmp_scenario.variables.size() < game.vm.script_vars.size()) {
            tmp_scenario.variables.resize(game.vm.script_vars.size(), 0);
        }
        for (usize i = 0u; i < game.vm.script_vars.size(); ++i) {
            tmp_scenario.variables[i] = game.vm.script_vars[i];
        }
        *out_scenario = std::move(tmp_scenario);
    }
    out_flags = std::move(tmp_flags);
    out_clock = tmp_clock;
}

} // namespace bof3::save
