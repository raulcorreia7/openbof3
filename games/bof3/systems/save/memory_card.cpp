// [bof3:save-memcard] PS1 128 KiB .mcr memory-card I/O and isolated MemoryCardFormat bridge.
#include <bof3/systems/save/memory_card.hpp>
#include <bof3/systems/save/world_snapshot.hpp>
#include <engine/core/bytes.hpp>

#include <algorithm>
#include <cstring>
#include <format>

namespace bof3::save {
namespace {

constexpr usize kPs1DirSizeOffset = 4u;
constexpr usize kPs1DirNextBlockOffset = 8u;
constexpr usize kPs1DirFilenameOffset = 10u;
constexpr usize kPs1DirFilenameBytes = 20u;
constexpr usize kPs1BrokenStartFrame = 16u;
constexpr usize kPs1BrokenCount = 20u;
constexpr usize kPs1HeaderMirrorFrame = 63u;
constexpr u8 kPs1StateFree = 0xA0u;
constexpr u8 kPs1StateDeletedFirst = 0xA1u;
constexpr u8 kPs1StateDeletedMid = 0xA2u;
constexpr u8 kPs1StateDeletedLast = 0xA3u;
constexpr u8 kPs1StateInUseFirst = 0x51u;
constexpr u16 kPs1NextEnd = 0xFFFFu;
constexpr u32 kPs1BrokenSentinel = 0xFFFFFFFFu;
constexpr usize kActivePartyLimit = 3u;
constexpr usize kRetailScriptVarCount = 4u;
constexpr usize kRetailMasterBitWords = 3u;
constexpr u32 kRetailMaxLevel = 99u;
constexpr i32 kRetailMaxStackCount = 99;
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

[[nodiscard]] u8 Ps1FrameXor(ByteSpan frame) noexcept {
    u8 x = 0u;
    for (usize i = 0u; i + 1u < kPs1MemCardFrameSize; ++i) {
        x ^= static_cast<u8>(frame[i]);
    }
    return x;
}

void UpdatePs1FrameChecksum(MutByteSpan frame) noexcept {
    frame[kPs1MemCardFrameSize - 1u] = byte{Ps1FrameXor(frame)};
}

[[nodiscard]] bool IsFreeState(u8 st) noexcept {
    return st == kPs1StateFree || st == kPs1StateDeletedFirst || st == kPs1StateDeletedMid ||
           st == kPs1StateDeletedLast;
}

[[nodiscard]] Str ReadDirFilename(ByteSpan frame) {
    Str name;
    for (usize i = 0u; i < kPs1DirFilenameBytes; ++i) {
        const char ch = static_cast<char>(frame[kPs1DirFilenameOffset + i]);
        if (ch == '\0') break;
        name.push_back(ch);
    }
    return name;
}

[[nodiscard]] usize PortIdx(MemoryCardPort port) noexcept {
    return port == MemoryCardPort::Port2 ? 1u : 0u;
}

} // namespace

std::vector<byte> MakeBlankMemoryCard() {
    std::vector<byte> card(kPs1MemCardSize, byte{0u});
    // Header frame 0: "MC" + 125 zero bytes + XOR checksum.
    card[0] = byte{'M'};
    card[1] = byte{'C'};
    UpdatePs1FrameChecksum(MutByteSpan{card.data(), kPs1MemCardFrameSize});

    // Directory frames 1..15: free (0xA0), next=0xFFFF, checksum.
    for (usize slot = 1u; slot <= kPs1MemCardSlotCount; ++slot) {
        MutByteSpan dir{card.data() + slot * kPs1MemCardFrameSize, kPs1MemCardFrameSize};
        ::core::StoreLe<u32>(dir.data(), kPs1StateFree);
        ::core::StoreLe<u16>(dir.data() + kPs1DirNextBlockOffset, kPs1NextEnd);
        UpdatePs1FrameChecksum(dir);
    }

    // Broken sector list frames 16..35: 0xFFFFFFFF + checksum.
    for (usize i = 0u; i < kPs1BrokenCount; ++i) {
        MutByteSpan frame{card.data() + (kPs1BrokenStartFrame + i) * kPs1MemCardFrameSize, kPs1MemCardFrameSize};
        ::core::StoreLe<u32>(frame.data(), kPs1BrokenSentinel);
        UpdatePs1FrameChecksum(frame);
    }

    // Header mirror at frame 63.
    std::memcpy(card.data() + kPs1HeaderMirrorFrame * kPs1MemCardFrameSize, card.data(), kPs1MemCardFrameSize);
    return card;
}

bool ValidateMemoryCard(ByteSpan card) noexcept {
    if (card.size() != kPs1MemCardSize) return false;
    if (card[0] != byte{'M'} || card[1] != byte{'C'}) return false;
    if (static_cast<u8>(card[kPs1MemCardFrameSize - 1u]) != Ps1FrameXor(card.subspan(0u, kPs1MemCardFrameSize))) {
        return false;
    }
    for (usize slot = 1u; slot <= kPs1MemCardSlotCount; ++slot) {
        const ByteSpan dir = card.subspan(slot * kPs1MemCardFrameSize, kPs1MemCardFrameSize);
        if (static_cast<u8>(dir[kPs1MemCardFrameSize - 1u]) != Ps1FrameXor(dir)) {
            return false;
        }
    }
    return true;
}

Str FormatRetailSlotFilename(u32 slot_1_based, StrView prefix) {
    const u32 idx = slot_1_based >= 1u ? (slot_1_based - 1u) : 0u;
    return std::format("{}{:02}", prefix, idx);
}

Expected<u32, MemoryCardError> WriteRetailSaveToCard(MutByteSpan card, u32 slot_1_based, const RetailSaveData& data,
                                                     StrView title, const ObsExtension* obs, StrView product_prefix) {
    if (card.size() != kPs1MemCardSize) return std::unexpected(MemoryCardError::InvalidCardSize);
    if (!ValidateMemoryCard(card)) return std::unexpected(MemoryCardError::CorruptHeader);
    if (slot_1_based < 1u || slot_1_based > kPs1MemCardSlotCount) {
        return std::unexpected(MemoryCardError::InvalidSlot);
    }

    auto encoded = EncodePs1SaveBlock(data, title, obs);
    if (!encoded) return std::unexpected(MemoryCardError::InvalidSaveData);

    const Str filename = FormatRetailSlotFilename(slot_1_based, product_prefix);
    MutByteSpan dir{card.data() + usize{slot_1_based} * kPs1MemCardFrameSize, kPs1MemCardFrameSize};
    std::ranges::fill(dir, byte{0u});
    ::core::StoreLe<u32>(dir.data(), kPs1StateInUseFirst);
    ::core::StoreLe<u32>(dir.data() + kPs1DirSizeOffset, static_cast<u32>(kPs1MemCardBlockBytes));
    ::core::StoreLe<u16>(dir.data() + kPs1DirNextBlockOffset, kPs1NextEnd);
    const usize copy_len = std::min(kPs1DirFilenameBytes, filename.size());
    std::memcpy(dir.data() + kPs1DirFilenameOffset, filename.data(), copy_len);
    UpdatePs1FrameChecksum(dir);

    MutByteSpan blk{card.data() + usize{slot_1_based} * kPs1MemCardBlockBytes, kPs1MemCardBlockBytes};
    std::memcpy(blk.data(), encoded->data(), kPs1MemCardBlockBytes);
    return slot_1_based;
}

Expected<DecodedPs1SaveBlock, MemoryCardError> ReadRetailSaveFromCard(ByteSpan card, u32 slot_1_based) {
    if (card.size() != kPs1MemCardSize) return std::unexpected(MemoryCardError::InvalidCardSize);
    if (!ValidateMemoryCard(card)) return std::unexpected(MemoryCardError::CorruptHeader);
    if (slot_1_based < 1u || slot_1_based > kPs1MemCardSlotCount) {
        return std::unexpected(MemoryCardError::InvalidSlot);
    }

    const ByteSpan dir = card.subspan(usize{slot_1_based} * kPs1MemCardFrameSize, kPs1MemCardFrameSize);
    const u8 state = static_cast<u8>(dir[0]);
    if (IsFreeState(state)) return std::unexpected(MemoryCardError::SlotEmpty);
    if (state != kPs1StateInUseFirst) return std::unexpected(MemoryCardError::CorruptChain);

    const ByteSpan blk = card.subspan(usize{slot_1_based} * kPs1MemCardBlockBytes, kPs1MemCardBlockBytes);
    auto decoded = DecodePs1SaveBlock(blk);
    if (!decoded) return std::unexpected(MemoryCardError::InvalidSaveData);
    return *decoded;
}

Expected<void, MemoryCardError> DeleteCardSlot(MutByteSpan card, u32 slot_1_based) {
    if (card.size() != kPs1MemCardSize) return std::unexpected(MemoryCardError::InvalidCardSize);
    if (!ValidateMemoryCard(card)) return std::unexpected(MemoryCardError::CorruptHeader);
    if (slot_1_based < 1u || slot_1_based > kPs1MemCardSlotCount) {
        return std::unexpected(MemoryCardError::InvalidSlot);
    }

    MutByteSpan dir{card.data() + usize{slot_1_based} * kPs1MemCardFrameSize, kPs1MemCardFrameSize};
    std::ranges::fill(dir, byte{0u});
    ::core::StoreLe<u32>(dir.data(), kPs1StateFree);
    ::core::StoreLe<u16>(dir.data() + kPs1DirNextBlockOffset, kPs1NextEnd);
    UpdatePs1FrameChecksum(dir);

    MutByteSpan blk{card.data() + usize{slot_1_based} * kPs1MemCardBlockBytes, kPs1MemCardBlockBytes};
    std::ranges::fill(blk, byte{0u});
    return {};
}

Expected<std::array<MemoryCardSlotInfo, kPs1MemCardSlotCount>, MemoryCardError> InspectMemoryCard(ByteSpan card,
                                                                                                  MemoryCardPort port) {
    if (card.size() != kPs1MemCardSize) return std::unexpected(MemoryCardError::InvalidCardSize);
    if (!ValidateMemoryCard(card)) return std::unexpected(MemoryCardError::CorruptHeader);

    std::array<MemoryCardSlotInfo, kPs1MemCardSlotCount> result{};
    for (u32 slot = 1u; slot <= kPs1MemCardSlotCount; ++slot) {
        auto& info = result[slot - 1u];
        info.port = port;
        info.slot = slot;
        const ByteSpan dir = card.subspan(usize{slot} * kPs1MemCardFrameSize, kPs1MemCardFrameSize);
        const u8 state = static_cast<u8>(dir[0]);
        if (IsFreeState(state)) {
            info.occupied = false;
            continue;
        }
        info.occupied = true;
        info.filename = ReadDirFilename(dir);
        info.size_bytes = ::core::LoadLe<u32>(dir.data() + kPs1DirSizeOffset);
        if (state != kPs1StateInUseFirst) {
            continue;
        }
        const ByteSpan blk = card.subspan(usize{slot} * kPs1MemCardBlockBytes, kPs1MemCardBlockBytes);
        auto decoded = DecodePs1SaveBlock(blk);
        if (decoded) {
            info.is_bof3_save = true;
            info.has_obs = decoded->obs.has_value();
            info.summary = decoded->data.summary;
        } else {
            info.corrupt = true;
        }
    }
    return result;
}

MemoryCardBrowser::MemoryCardBrowser() {
    FormatCard(MemoryCardPort::Port1);
    FormatCard(MemoryCardPort::Port2);
}

Expected<void, MemoryCardError> MemoryCardBrowser::LoadCard(MemoryCardPort port, std::vector<byte> card_bytes) {
    const usize idx = PortIdx(port);
    if (card_bytes.empty()) {
        m_last_errors[idx] = MemoryCardError::CardNotFound;
        return std::unexpected(MemoryCardError::CardNotFound);
    }
    if (card_bytes.size() != kPs1MemCardSize) {
        m_last_errors[idx] = MemoryCardError::InvalidCardSize;
        return std::unexpected(MemoryCardError::InvalidCardSize);
    }
    if (!ValidateMemoryCard(card_bytes)) {
        m_last_errors[idx] = MemoryCardError::CorruptHeader;
        return std::unexpected(MemoryCardError::CorruptHeader);
    }
    m_cards[idx] = std::move(card_bytes);
    m_last_errors[idx] = MemoryCardError::None;
    RefreshPort(port);
    return {};
}

void MemoryCardBrowser::FormatCard(MemoryCardPort port) {
    const usize idx = PortIdx(port);
    m_cards[idx] = MakeBlankMemoryCard();
    m_last_errors[idx] = MemoryCardError::None;
    RefreshPort(port);
}

MemoryCardError MemoryCardBrowser::LastError(MemoryCardPort port) const noexcept {
    return m_last_errors[PortIdx(port)];
}

ByteSpan MemoryCardBrowser::CardBytes(MemoryCardPort port) const noexcept {
    return m_cards[PortIdx(port)];
}

MutByteSpan MemoryCardBrowser::MutableCardBytes(MemoryCardPort port) noexcept {
    return m_cards[PortIdx(port)];
}

void MemoryCardBrowser::SelectPort(MemoryCardPort port) noexcept {
    m_active_port = port;
}

void MemoryCardBrowser::TogglePort() noexcept {
    m_active_port = (m_active_port == MemoryCardPort::Port1) ? MemoryCardPort::Port2 : MemoryCardPort::Port1;
}

void MemoryCardBrowser::SelectSlot(u32 slot_1_based) noexcept {
    m_selected_slot = std::clamp<u32>(slot_1_based, 1u, static_cast<u32>(kPs1MemCardSlotCount));
}

void MemoryCardBrowser::MoveCursor(i32 delta) noexcept {
    const i32 count = static_cast<i32>(kPs1MemCardSlotCount);
    const i32 zero_based = static_cast<i32>(m_selected_slot - 1u);
    const i32 wrapped = ((zero_based + delta) % count + count) % count;
    m_selected_slot = static_cast<u32>(wrapped + 1);
}

const std::array<MemoryCardSlotInfo, kPs1MemCardSlotCount>& MemoryCardBrowser::ActiveSlots() const noexcept {
    return m_slots[PortIdx(m_active_port)];
}

const MemoryCardSlotInfo& MemoryCardBrowser::SelectedSlotInfo() const noexcept {
    return m_slots[PortIdx(m_active_port)][m_selected_slot - 1u];
}

Expected<u32, MemoryCardError> MemoryCardBrowser::SaveToSelected(const RetailSaveData& data, StrView title,
                                                                 const ObsExtension* obs) {
    auto res = WriteRetailSaveToCard(MutableCardBytes(m_active_port), m_selected_slot, data, title, obs);
    if (res) RefreshPort(m_active_port);
    return res;
}

Expected<DecodedPs1SaveBlock, MemoryCardError> MemoryCardBrowser::LoadFromSelected() const {
    return ReadRetailSaveFromCard(CardBytes(m_active_port), m_selected_slot);
}

Expected<void, MemoryCardError> MemoryCardBrowser::DeleteSelected() {
    auto res = DeleteCardSlot(MutableCardBytes(m_active_port), m_selected_slot);
    if (res) RefreshPort(m_active_port);
    return res;
}

void MemoryCardBrowser::RefreshPort(MemoryCardPort port) {
    auto inspected = InspectMemoryCard(m_cards[PortIdx(port)], port);
    if (inspected) {
        m_slots[PortIdx(port)] = std::move(*inspected);
    }
}

namespace {

constexpr usize kRetailCharCount = 8u;
constexpr usize kRetailNameLen = 5u;
constexpr usize kRetailEquipSlots = 6u;
constexpr usize kRetailInvCats = 4u;
constexpr usize kRetailInvSlotsPerCat = 128u;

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

void ImportRetailParty(const RetailSaveData& sd, SaveGame& game) {
    game.party.clear();
    for (usize i = 0u; i < kRetailCharCount; ++i) {
        const auto& rc = sd.characters[i];
        const bool present = rc.level > 0u || rc.name[0] != 0u || rc.hp > 0u;
        if (!present) continue;
        PartyMember pm{};
        pm.character_id = rc.character_id;
        pm.name = DecodeRetailName(rc.name);
        pm.joined = true;
        pm.active = (i < kActivePartyLimit);
        pm.is_leader = (i == 0u);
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
    game.play_clock = {.hours = sd.play_clock.hours,
                       .minutes = sd.play_clock.minutes,
                       .seconds = sd.play_clock.seconds,
                       .thirtieths = sd.play_clock.thirtieths};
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
    game.field.player_y_fixed = static_cast<i32>(sd.entry_y);
    game.field.player_facing = sd.entry_facing;
    game.field.return_area_id = sd.return_point.area_id;
    game.field.return_x_fixed = static_cast<i32>(sd.return_point.x);
    game.field.return_y_fixed = static_cast<i32>(sd.return_point.y);
    game.field.return_pending = sd.return_point.pending;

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

void ExportRetailParty(const SaveGame& game, RetailSaveData& sd) noexcept {
    const usize count = std::min(kRetailCharCount, game.party.size());
    for (usize i = 0u; i < count; ++i) {
        const auto& pm = game.party[i];
        auto& rc = sd.characters[i];
        EncodeRetailName(pm.name, rc.name);
        rc.character_id = static_cast<u8>(pm.character_id);
        rc.level = static_cast<u8>(std::min<u32>(pm.level, kRetailMaxLevel));
        rc.exp = static_cast<u32>(pm.exp);
        rc.hp = ::core::ClampTo<u16>(pm.hp, i64{0}, i64{kRetailMaxU16});
        rc.stats.max_hp = ::core::ClampTo<u16>(pm.max_hp, i64{1}, i64{kRetailMaxU16});
        rc.ap = ::core::ClampTo<u16>(pm.ap, i64{0}, i64{kRetailMaxU16});
        rc.stats.max_ap = ::core::ClampTo<u16>(pm.max_ap, i64{1}, i64{kRetailMaxU16});
        rc.stats.power = ::core::ClampTo<u16>(pm.power, i64{0}, i64{kRetailMaxU16});
        rc.stats.defense = ::core::ClampTo<u16>(pm.defense, i64{0}, i64{kRetailMaxU16});
        rc.stats.agility = ::core::ClampTo<u16>(pm.agility, i64{0}, i64{kRetailMaxU16});
        rc.stats.intelligence = ::core::ClampTo<u16>(pm.intelligence, i64{0}, i64{kRetailMaxU16});
        rc.willpower = ::core::ClampTo<u8>(pm.willpower, i64{0}, i64{kRetailMaxU8});
        rc.status = static_cast<u16>(pm.status_mask & kRetailU16Mask);
        rc.fatigue = ::core::ClampTo<u8>(pm.fatigue, i32{0}, i32{kRetailMaxFatigue});
        rc.master_id = pm.master_id;
        rc.master_level = pm.master_level;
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
        sd.inventory_counts[st.category][slot] = static_cast<u8>(std::min<i32>(st.quantity, kRetailMaxStackCount));
        ++slot;
    }
    const usize vcount = std::min(inv.vital_items.size(), sizeof(sd.vital_item_ids));
    for (usize i = 0u; i < vcount; ++i) sd.vital_item_ids[i] = static_cast<u8>(inv.vital_items[i] & kRetailU8Mask);
    const usize acount = std::min(inv.ability_stock.size(), sizeof(sd.ability_stock));
    for (usize i = 0u; i < acount; ++i) sd.ability_stock[i] = static_cast<u8>(inv.ability_stock[i] & kRetailU8Mask);
}

[[nodiscard]] RetailSaveData ToRetailSaveData(const SaveGame& game) noexcept {
    RetailSaveData sd{};
    sd.play_clock = {.hours = game.play_clock.hours,
                     .minutes = game.play_clock.minutes,
                     .seconds = game.play_clock.seconds,
                     .thirtieths = game.play_clock.thirtieths};
    sd.message_speed = game.config.message_speed;
    sd.window_style = game.config.window_style;
    sd.window_clut = game.config.window_clut;
    sd.snd_mono = game.config.mono_sound ? 1u : 0u;
    sd.auto_run = game.config.autorun ? 1u : 0u;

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

    sd.area_id = game.field.area_id;
    sd.entry_x = static_cast<u32>(game.field.player_x_fixed);
    sd.entry_y = static_cast<u32>(game.field.player_y_fixed);
    sd.entry_facing = game.field.player_facing;
    sd.return_point.area_id = game.field.return_area_id;
    sd.return_point.x = static_cast<u32>(game.field.return_x_fixed);
    sd.return_point.y = static_cast<u32>(game.field.return_y_fixed);
    sd.return_point.pending = game.field.return_pending;

    sd.scene_step = game.vm.scene_step;
    sd.scene_event_timer = game.vm.scene_event_timer;
    for (usize i = 0u; i < kRetailScriptVarCount; ++i) {
        sd.script_vars[i] = static_cast<u8>(static_cast<u32>(game.vm.script_vars[i]) & kRetailU8Mask);
    }

    ExportRetailParty(game, sd);
    ExportRetailInventory(game.inventory, sd);
    FinalizeRetailSaveData(sd);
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
