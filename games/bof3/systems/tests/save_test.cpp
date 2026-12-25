#include <bof3/systems/save/memory_card.hpp>
#include <bof3/systems/save/ps1_save_data.hpp>
#include <bof3/systems/save/world_snapshot.hpp>
#include <engine/core/save/vfs_save_store.hpp>
#include <engine/core/vfs/vfs_mount.hpp>

#include <cstring>
#include <doctest/doctest.h>
#include <map>

using namespace bof3::save;
using namespace core;

namespace {

class InMemoryWritableMount final : public io::WritableMount {
public:
    std::expected<io::EntryInfo, io::VfsError> Stat(std::string_view path) const override {
        const auto it = m_files.find(std::string{path});
        if (it == m_files.end()) return std::unexpected(io::VfsError::NotFound);
        return io::EntryInfo{.size = it->second.size(), .directory = false};
    }
    std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> Open(std::string_view path) const override {
        const auto it = m_files.find(std::string{path});
        if (it == m_files.end()) return std::unexpected(io::VfsError::NotFound);
        return std::make_unique<io::MemorySource>(std::span<const std::byte>{it->second});
    }
    std::expected<std::vector<io::DirEntry>, io::VfsError> List(std::string_view) const override {
        std::vector<io::DirEntry> out;
        for (const auto& [name, data] : m_files) {
            (void)data;
            out.push_back(io::DirEntry{.name = name, .directory = false});
        }
        return out;
    }
    std::expected<void, io::VfsError> Replace(std::string_view path, std::span<const std::byte> bytes) const override {
        m_files[std::string{path}].assign(bytes.begin(), bytes.end());
        return {};
    }
    std::expected<void, io::VfsError> Remove(std::string_view path) const override {
        m_files.erase(std::string{path});
        return {};
    }

private:
    mutable std::map<std::string, std::vector<std::byte>> m_files;
};

RetailSaveData MakeSampleRetailSave(u16 area_id, u32 zenny, u8 level, u8 hours) {
    RetailSaveData sd{};
    sd.area_id = area_id;
    sd.entry_x = 0x00120000u;
    sd.entry_y = 0x00088000u;
    sd.entry_facing = 2u;
    sd.zenny = zenny;
    sd.window_style = 1u;
    sd.window_clut = 2u;
    sd.play_clock = {.hours = hours, .minutes = 34u, .seconds = 56u, .thirtieths = 12u};
    sd.party.order[0][0] = 0u;
    sd.party.order[0][1] = 2u;
    sd.party.order[0][2] = 3u;
    std::memcpy(sd.characters[0].name, "Ryu\0\0", 5u);
    sd.characters[0].level = level;
    sd.characters[0].exp = 12345u;
    sd.characters[0].hp = 95u;
    sd.characters[0].ap = 22u;
    sd.characters[0].equip.weapon = 4u;
    sd.characters[0].equip.shield = 2u;
    sd.characters[0].equip.helmet = 1u;
    sd.characters[0].equip.armor = 3u;
    sd.characters[0].equip.accessories[0] = 5u;
    sd.characters[0].equip.accessories[1] = 6u;
    sd.found_genes = 0x0003FFFFu;
    sd.battle_count = 42u;
    FinalizeRetailSaveData(sd);
    return sd;
}

} // namespace

TEST_CASE("bof3_save RetailSaveData matches exact 0x10B0 layout and PS1 additive checksum") {
    RetailSaveData sd = MakeSampleRetailSave(24u, 2500u, 9u, 3u);
    CHECK(sizeof(RetailSaveData) == 0x10B0u);
    CHECK(VerifyRetailSaveChecksum(sd));

    // Mutate one byte and confirm checksum mismatch is caught.
    sd.zenny += 1u;
    CHECK_FALSE(VerifyRetailSaveChecksum(sd));
}

TEST_CASE("bof3_save bidirectional .mcr parity with OBS2 extension and bof3-classic slot format") {
    auto card = MakeBlankMemoryCard();
    REQUIRE(ValidateMemoryCard(card));

    const RetailSaveData sd = MakeSampleRetailSave(24u, 7777u, 12u, 5u);
    const Obs2Extension obs2{
        .version = kObs2Version,
        .flags = 0x05u,
        .active_mod_hash = 0xCAFEBABE12345678ull,
        .sideband_rng_seed = 987654u,
        .area_slug = "area024",
        .hero_full_name = "Ryu",
        .enabled_mods = {"base", "enhanced_modern"},
    };

    const auto written = WriteRetailSaveToCard(card, 1u, sd, "BREATH OF FIRE III", &obs2);
    REQUIRE(written.has_value());
    CHECK(*written == 1u);
    CHECK(ValidateMemoryCard(card));

    // Verify PS1 directory filename matches bof3-classic card1.mcr convention ("BASCUS-94228BOF300").
    const auto slots = InspectMemoryCard(card, MemoryCardPort::Port1);
    REQUIRE(slots.has_value());
    CHECK((*slots)[0].occupied);
    CHECK((*slots)[0].is_bof3_save);
    CHECK((*slots)[0].has_obs2);
    CHECK((*slots)[0].filename == "BASCUS-94228BOF300");
    CHECK((*slots)[0].summary.level == 12u);

    // Read back both the exact 0x10B0 retail SaveData and the OBS2 modern extension.
    const auto decoded = ReadRetailSaveFromCard(card, 1u);
    REQUIRE(decoded.has_value());
    CHECK(decoded->header.magic[0] == 'S');
    CHECK(decoded->header.magic[1] == 'C');
    CHECK(std::memcmp(&decoded->data, &sd, sizeof(RetailSaveData)) == 0);
    REQUIRE(decoded->obs2.has_value());
    CHECK(decoded->obs2->active_mod_hash == obs2.active_mod_hash);
    CHECK(decoded->obs2->area_slug == "area024");
    CHECK(decoded->obs2->enabled_mods.size() == 2u);

    // Retail-only reader checking only first 0x12B0 bytes still validates checksum cleanly.
    const ByteSpan retail_only{card.data() + kPs1MemCardBlockBytes, kRetailSaveFileSize};
    const auto retail_decoded = DecodePs1SaveBlock(retail_only);
    REQUIRE(retail_decoded.has_value());
    CHECK_FALSE(retail_decoded->obs2.has_value());
    CHECK(retail_decoded->data.zenny == 7777u);
}

TEST_CASE("bof3_save MemoryCardBrowser supports all 15 blocks across Port 1 and Port 2") {
    MemoryCardBrowser browser{};
    CHECK(browser.ActivePort() == MemoryCardPort::Port1);
    CHECK(browser.SelectedSlot() == 1u);

    // Save to slots 1, 7, 15 on Port 1.
    for (const u32 slot : {1u, 7u, 15u}) {
        browser.SelectSlot(slot);
        const auto sd = MakeSampleRetailSave(static_cast<u16>(slot), slot * 100u, static_cast<u8>(slot), 1u);
        REQUIRE(browser.SaveToSelected(sd).has_value());
    }

    // Switch to Port 2 and save to slots 1, 10, 15.
    browser.TogglePort();
    CHECK(browser.ActivePort() == MemoryCardPort::Port2);
    for (const u32 slot : {1u, 10u, 15u}) {
        browser.SelectSlot(slot);
        const auto sd =
            MakeSampleRetailSave(static_cast<u16>(100u + slot), slot * 500u, static_cast<u8>(20u + slot), 2u);
        REQUIRE(browser.SaveToSelected(sd).has_value());
    }

    // Verify slot 15 on Port 2 has its own independent data.
    browser.SelectSlot(15u);
    const auto p2_s15 = browser.LoadFromSelected();
    REQUIRE(p2_s15.has_value());
    CHECK(p2_s15->data.area_id == 115u);
    CHECK(p2_s15->data.zenny == 7500u);
    CHECK(browser.SelectedSlotInfo().filename == "BASCUS-94228BOF314");

    // Switch back to Port 1 and verify slot 15 is untouched.
    browser.SelectPort(MemoryCardPort::Port1);
    browser.SelectSlot(15u);
    const auto p1_s15 = browser.LoadFromSelected();
    REQUIRE(p1_s15.has_value());
    CHECK(p1_s15->data.area_id == 15u);
    CHECK(p1_s15->data.zenny == 1500u);

    // Delete slot 7 on Port 1 and verify cursor wrap-around.
    browser.SelectSlot(7u);
    REQUIRE(browser.DeleteSelected().has_value());
    CHECK_FALSE(browser.SelectedSlotInfo().occupied);
    browser.SelectSlot(1u);
    browser.MoveCursor(-1);
    CHECK(browser.SelectedSlot() == 15u);
}

TEST_CASE("bof3_save SaveGame hot-reload serialization captures complete world state with DynamicBitset") {
    SaveGame src{};
    src.game_mode = 6u;   // Battle
    src.return_mode = 5u; // Field
    src.hero_name = "Ryu";
    src.tick_count = 98765u;
    src.save_count = 4u;
    src.play_clock = {.hours = 11u, .minutes = 22u, .seconds = 33u, .thirtieths = 15u};
    src.rng = {.retail_seed = 0x12345678u, .sideband_seed = 0xDEADBEEFCAFEBABEull, .rng_mode = 0u};
    src.config = {.message_speed = 2, .window_style = 3u, .window_clut = 1u, .autorun = true, .widescreen = true};
    src.flags.scenario_rows[0][0] = 0xA5u;
    src.flags.event_flags[5] = 0x3Cu;
    src.flags.chest_flags[2] = 0x0Fu;
    src.flags.found_genes = 0x00001234u;
    src.flags.SetExtendedFlag(7u, true);
    src.flags.SetExtendedFlag(128u, true);
    src.flags.SetExtendedFlag(513u, true);
    src.progression.chapter = 1u;
    src.progression.battle_count = 17u;
    src.progression.fairy_count = 6;
    src.party.push_back(PartyMember{
        .character_id = 0u,
        .name = "Ryu",
        .joined = true,
        .active = true,
        .is_leader = true,
        .level = 8u,
        .exp = 4321u,
        .hp = 64,
        .max_hp = 88,
        .ap = 12,
        .max_ap = 24,
        .power = 19,
        .defense = 14,
        .agility = 11,
        .intelligence = 10,
        .equip_slots = {1u, 2u, 3u, 4u, 5u, 6u},
        .learned_abilities = {10u, 11u, 12u},
        .spliced_genes = {1u, 4u},
        .dragon_transformed = true,
        .dragon_form_id = 2u,
    });
    src.inventory.zenny = 3456;
    src.inventory.stacks.push_back({.item_id = 1u, .category = 0u, .quantity = 9});
    src.inventory.vital_items = {3u, 7u};
    src.inventory.ability_stock = {14u, 22u};
    src.field.area_id = 24u;
    src.field.area_slug = "area024";
    src.field.player_x_fixed = 0x00154000;
    src.field.player_y_fixed = 0x0009C000;
    src.field.camera_angle_12bit = 1024u;
    src.field.encounter_gauge = 180u;
    src.field.actors.push_back({.actor_id = 5u, .x_fixed = 0x10000, .y_fixed = 0x20000, .facing = 3u});
    src.battle.in_battle = true;
    src.battle.encounter_id = 101u;
    src.battle.turn_number = 3u;
    src.battle.turn_queue = {0u, 1u, 2u};
    src.battle.enemies.push_back({.enemy_id = 12u, .name = "Goblin", .hp = 18, .max_hp = 35, .alive = true});
    src.vm.scenario_id = 1u;
    src.vm.scene_step = 4u;
    src.vm.script_vars = {1, -2, 3, 4};
    src.vm.vm_pc = 0x0048u;
    src.vm.vm_call_stack = {0x0010u, 0x0024u};

    const auto bytes = SerializeSaveGame(src);
    const auto restored = DeserializeSaveGame(bytes);
    REQUIRE(restored.has_value());
    CHECK(*restored == src);
    CHECK(restored->flags.TestExtendedFlag(7u));
    CHECK(restored->flags.TestExtendedFlag(128u));
    CHECK(restored->flags.TestExtendedFlag(513u));
    CHECK_FALSE(restored->flags.TestExtendedFlag(127u));

    // Corruption detection.
    auto corrupted = bytes;
    corrupted.back() ^= byte{0xFFu};
    CHECK(DeserializeSaveGame(corrupted).error() == SaveError::ChecksumMismatch);

    // Truncation detection.
    CHECK(DeserializeSaveGame(ByteSpan{bytes.data(), 8u}).error() == SaveError::Truncated);
}

TEST_CASE(
    "bof3_save ArchiveFormat dogfoods io::MemorySaveSlotStore + zstd OBSV, ToJSON/FromJSON, and magic-sniffing Load") {
    SaveGame src{};
    src.hero_name = "Ryu";
    src.play_clock = {.hours = 7u, .minutes = 15u, .seconds = 42u, .thirtieths = 5u};
    src.config = {.message_speed = 1, .window_style = 2u, .window_clut = 1u, .autorun = true, .widescreen = true};
    src.flags.found_genes = 0x000000FFu;
    src.flags.SetExtendedFlag(42u, true);
    src.flags.SetExtendedFlag(256u, true);
    src.progression.battle_count = 33u;
    src.progression.fairy_count = 4;
    src.inventory.zenny = 9876;
    src.inventory.stacks.push_back({.item_id = 2u, .category = 0u, .quantity = 5});
    src.field.area_id = 24u;
    src.field.area_slug = "area024";
    src.field.player_x_fixed = 0x00120000;
    src.field.player_y_fixed = 0x00088000;
    src.party.push_back(PartyMember{
        .character_id = 0u,
        .name = "Ryu",
        .joined = true,
        .active = true,
        .is_leader = true,
        .level = 14u,
        .exp = 9999u,
        .hp = 120,
        .max_hp = 140,
        .ap = 30,
        .max_ap = 45,
        .power = 28,
        .defense = 20,
        .agility = 18,
        .intelligence = 15,
        .willpower = 12,
        .equip_slots = {1u, 2u, 3u, 4u, 5u, 6u},
    });

    // 1. ArchiveFormat via io::MemorySaveSlotStore and io::VFSSaveStore (zstd OBSZ).
    io::MemorySaveSlotStore store{"player1"};
    REQUIRE(ArchiveFormat::SaveToSlot(store, "slot_main", src, "Cedar Woods").has_value());
    const auto loaded_from_store = ArchiveFormat::LoadFromSlot(store, "slot_main");
    REQUIRE(loaded_from_store.has_value());
    CHECK(*loaded_from_store == src);

    auto mem_mount = std::make_shared<InMemoryWritableMount>();
    io::VFSSaveStore vfs_store{
        mem_mount,
        io::VFSSaveStoreOptions{.profile_id = "player1", .archive_path = "bof3_saves.obsz", .compress_zstd = true}};
    REQUIRE(ArchiveFormat::SaveToSlot(vfs_store, "slot_main", src, "Cedar Woods").has_value());
    io::VFSSaveStore vfs_reloaded{
        mem_mount,
        io::VFSSaveStoreOptions{.profile_id = "player1", .archive_path = "bof3_saves.obsz", .compress_zstd = true}};
    REQUIRE(vfs_reloaded.Reload().has_value());
    const auto loaded_from_vfs = ArchiveFormat::LoadFromSlot(vfs_reloaded, "slot_main");
    REQUIRE(loaded_from_vfs.has_value());
    CHECK(*loaded_from_vfs == src);

    // 2. ToJSON / FromJSON round-trip.
    const Str json_str = ToJSON(src);
    CHECK(json_str.find("\"hero_name\":\"Ryu\"") != Str::npos);
    const auto from_json = FromJSON(json_str);
    REQUIRE(from_json.has_value());
    CHECK(*from_json == src);

    // 3. Magic-sniffing save::Load(ByteSpan) across all 5 formats.
    const auto obsv_bytes = Save(src, Format::Archive);
    REQUIRE(obsv_bytes.has_value());
    CHECK(obsv_bytes->size() >= 4u);
    CHECK((*obsv_bytes)[0] == byte{'O'});
    CHECK((*obsv_bytes)[1] == byte{'B'});
    CHECK((*obsv_bytes)[2] == byte{'S'});
    CHECK((*obsv_bytes)[3] == byte{'V'});
    const auto loaded_obsv = Load(*obsv_bytes);
    REQUIRE(loaded_obsv.has_value());
    CHECK(*loaded_obsv == src);

    const auto obws_bytes = Save(src, Format::Binary);
    REQUIRE(obws_bytes.has_value());
    const auto loaded_obws = Load(*obws_bytes);
    REQUIRE(loaded_obws.has_value());
    CHECK(*loaded_obws == src);

    const auto json_bytes = Save(src, Format::Json);
    REQUIRE(json_bytes.has_value());
    const auto loaded_json = Load(*json_bytes);
    REQUIRE(loaded_json.has_value());
    CHECK(*loaded_json == src);

    // 4. Isolated MemoryCardFormat: .mcr ("MC") and raw 0x10B0 block round-trip + magic-sniffing Load.
    const auto mcr_bytes = MemoryCardFormat::ExportMemoryCard(src, 1u, "BREATH OF FIRE III");
    REQUIRE(mcr_bytes.has_value());
    CHECK(mcr_bytes->size() == kPs1MemCardSize);
    const auto loaded_mcr = Load(*mcr_bytes);
    REQUIRE(loaded_mcr.has_value());
    CHECK(loaded_mcr->hero_name == "Ryu");
    CHECK(loaded_mcr->inventory.zenny == 9876);
    CHECK(loaded_mcr->field.area_id == 24u);
    CHECK(loaded_mcr->field.area_slug == "area024");
    REQUIRE_FALSE(loaded_mcr->party.empty());
    CHECK(loaded_mcr->party[0].level == 14u);

    const auto raw_ps1 = Save(src, Format::RawPs1Block);
    REQUIRE(raw_ps1.has_value());
    CHECK(raw_ps1->size() == kRetailSaveBlockSize);
    const auto loaded_raw = Load(*raw_ps1);
    REQUIRE(loaded_raw.has_value());
    CHECK(loaded_raw->inventory.zenny == 9876);
    CHECK(loaded_raw->field.area_id == 24u);
}
