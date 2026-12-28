#include <bof3/assets/schema/content.hpp>
#include <bof3/systems/core/flag_bank.hpp>
#include <bof3/systems/core/play_clock.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/systems/field/controller.hpp>
#include <bof3/systems/party/party.hpp>
#include <bof3/systems/save/memory_card.hpp>
#include <bof3/systems/save/ps1_save_data.hpp>
#include <bof3/systems/save/world_snapshot.hpp>
#include <bof3/systems/script/setup_stream_vm.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/save/archive.hpp>
#include <engine/core/vfs/mount.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace {

using namespace bof3::core;
using namespace bof3::save;
using namespace ::core;
using ::core::literals::operator""_id;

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

SaveGame MakeRichSaveGame() {
    SaveGame src{};
    src.game_mode = 6u;
    src.return_mode = 5u;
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
    return src;
}

SaveGame MakeArchiveSampleSave() {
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
    return src;
}

[[nodiscard]] Str ReadPackFile(const std::filesystem::path& path) {
    std::ifstream in(path);
    REQUIRE(in.is_open());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

[[nodiscard]] sim::ModScriptSet LoadPackScripts(StrView id, const std::filesystem::path& pack_dir) {
    sim::ModScriptSet set{};
    set.mod_id = Str{id};
    const auto data_path = pack_dir / "scripts" / "data.luau";
    const auto ctrl_path = pack_dir / "scripts" / "control.luau";
    if (std::filesystem::exists(data_path)) set.data_luau = ReadPackFile(data_path);
    if (std::filesystem::exists(ctrl_path)) set.control_luau = ReadPackFile(ctrl_path);
    return set;
}

TEST_CASE("bof3_save RetailSaveData matches exact 0x10B0 layout and PS1 additive checksum") {
    RetailSaveData sd = MakeSampleRetailSave(24u, 2500u, 9u, 3u);
    CHECK(sizeof(RetailSaveData) == 0x10B0u);
    CHECK(VerifyRetailSaveChecksum(sd));

    sd.zenny += 1u;
    CHECK_FALSE(VerifyRetailSaveChecksum(sd));
}

TEST_CASE("bof3_save bidirectional .mcr round-trip with OBS1 extension and PS1 slot format") {
    auto card = MakeBlankMemoryCard();
    REQUIRE(ValidateMemoryCard(card));

    const RetailSaveData sd = MakeSampleRetailSave(24u, 7777u, 12u, 5u);
    const ObsExtension obs{
        .version = kObsExtensionVersion,
        .flags = 0x05u,
        .active_mod_hash = 0xCAFEBABE12345678ull,
        .sideband_rng_seed = 987654u,
        .area_slug = "area024",
        .hero_full_name = "Ryu",
        .enabled_mods = {"base", "enhanced_modern"},
    };

    const auto written = WriteRetailSaveToCard(card, 1u, sd, "BREATH OF FIRE III", &obs);
    REQUIRE(written.has_value());
    CHECK(*written == 1u);
    CHECK(ValidateMemoryCard(card));

    const auto slots = InspectMemoryCard(card, MemoryCardPort::Port1);
    REQUIRE(slots.has_value());
    CHECK((*slots)[0].occupied);
    CHECK((*slots)[0].is_bof3_save);
    CHECK((*slots)[0].has_obs);
    CHECK((*slots)[0].filename == "BASCUS-94228BOF300");
    CHECK((*slots)[0].summary.level == 12u);

    const auto decoded = ReadRetailSaveFromCard(card, 1u);
    REQUIRE(decoded.has_value());
    CHECK(decoded->header.magic[0] == 'S');
    CHECK(decoded->header.magic[1] == 'C');
    CHECK(std::memcmp(&decoded->data, &sd, sizeof(RetailSaveData)) == 0);
    REQUIRE(decoded->obs.has_value());
    CHECK(decoded->obs->active_mod_hash == obs.active_mod_hash);
    CHECK(decoded->obs->area_slug == "area024");
    CHECK(decoded->obs->enabled_mods.size() == 2u);

    const ByteSpan retail_only{card.data() + kPs1MemCardBlockBytes, kRetailSaveFileSize};
    const auto retail_decoded = DecodePs1SaveBlock(retail_only);
    REQUIRE(retail_decoded.has_value());
    CHECK_FALSE(retail_decoded->obs.has_value());
    CHECK(retail_decoded->data.zenny == 7777u);
}

TEST_CASE("bof3_save MemoryCardBrowser supports all 15 blocks across Port 1 and Port 2") {
    MemoryCardBrowser browser{};
    CHECK(browser.ActivePort() == MemoryCardPort::Port1);
    CHECK(browser.SelectedSlot() == 1u);

    for (const u32 slot : {1u, 7u, 15u}) {
        browser.SelectSlot(slot);
        REQUIRE(
            browser.SaveToSelected(MakeSampleRetailSave(static_cast<u16>(slot), slot * 100u, static_cast<u8>(slot), 1u))
                .has_value());
    }

    browser.TogglePort();
    CHECK(browser.ActivePort() == MemoryCardPort::Port2);
    for (const u32 slot : {1u, 10u, 15u}) {
        browser.SelectSlot(slot);
        REQUIRE(browser
                    .SaveToSelected(MakeSampleRetailSave(static_cast<u16>(100u + slot), slot * 500u,
                                                         static_cast<u8>(20u + slot), 2u))
                    .has_value());
    }

    browser.SelectSlot(15u);
    const auto p2_s15 = browser.LoadFromSelected();
    REQUIRE(p2_s15.has_value());
    CHECK(p2_s15->data.area_id == 115u);
    CHECK(p2_s15->data.zenny == 7500u);
    CHECK(browser.SelectedSlotInfo().filename == "BASCUS-94228BOF314");

    browser.SelectPort(MemoryCardPort::Port1);
    browser.SelectSlot(15u);
    const auto p1_s15 = browser.LoadFromSelected();
    REQUIRE(p1_s15.has_value());
    CHECK(p1_s15->data.area_id == 15u);
    CHECK(p1_s15->data.zenny == 1500u);

    browser.SelectSlot(7u);
    REQUIRE(browser.DeleteSelected().has_value());
    CHECK_FALSE(browser.SelectedSlotInfo().occupied);
    browser.SelectSlot(1u);
    browser.MoveCursor(-1);
    CHECK(browser.SelectedSlot() == 15u);
}

TEST_CASE("bof3_save SaveGame hot-reload serialization captures complete world state with DynamicBitset") {
    const SaveGame src = MakeRichSaveGame();
    const auto bytes = SerializeSaveGame(src);
    const auto restored = DeserializeSaveGame(bytes);
    REQUIRE(restored.has_value());
    CHECK(*restored == src);
    CHECK(restored->flags.TestExtendedFlag(7u));
    CHECK(restored->flags.TestExtendedFlag(128u));
    CHECK(restored->flags.TestExtendedFlag(513u));
    CHECK_FALSE(restored->flags.TestExtendedFlag(127u));

    auto corrupted = bytes;
    corrupted.back() ^= byte{0xFFu};
    CHECK(DeserializeSaveGame(corrupted).error() == SaveError::ChecksumMismatch);
    CHECK(DeserializeSaveGame(ByteSpan{bytes.data(), 8u}).error() == SaveError::Truncated);
}

TEST_CASE("bof3_save ArchiveFormat dogfoods MemorySaveSlotStore, zstd OBSV, JSON, and magic-sniffing Load") {
    const SaveGame src = MakeArchiveSampleSave();

    io::MemorySaveSlotStore store{"player1"};
    REQUIRE(ArchiveFormat::SaveToSlot(store, "slot_main", src, "Cedar Woods").has_value());
    const auto loaded_from_store = ArchiveFormat::LoadFromSlot(store, "slot_main");
    REQUIRE(loaded_from_store.has_value());
    CHECK(*loaded_from_store == src);

    const Str json_str = ToJSON(src);
    CHECK(json_str.find("\"hero_name\":\"Ryu\"") != Str::npos);
    const auto from_json = FromJSON(json_str);
    REQUIRE(from_json.has_value());
    CHECK(*from_json == src);

    const auto obsv_bytes = Save(src, Format::Archive);
    REQUIRE(obsv_bytes.has_value());
    CHECK(obsv_bytes->size() >= 4u);
    CHECK((*obsv_bytes)[0] == byte{'O'});
    CHECK((*obsv_bytes)[1] == byte{'B'});
    CHECK((*obsv_bytes)[2] == byte{'S'});
    CHECK((*obsv_bytes)[3] == byte{'V'});
    CHECK(*Load(*obsv_bytes) == src);

    const auto obws_bytes = Save(src, Format::Binary);
    REQUIRE(obws_bytes.has_value());
    CHECK(*Load(*obws_bytes) == src);

    const auto json_bytes = Save(src, Format::Json);
    REQUIRE(json_bytes.has_value());
    CHECK(*Load(*json_bytes) == src);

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

TEST_CASE("All 26 zero-alloc FrameArena RulePipelines register, execute, and rewind cleanly") {
    REQUIRE(kAllRulePipelines.size() == 26u);

    sim::RulePipelineRegistry registry;
    FrameArena arena;
    RegisterArenaRulePipelines(registry);

    for (const StrView name : kAllRulePipelines) {
        const auto res = EvaluateArenaRule(registry, arena, StrID{name}, 42.0);
        CHECK(res.value == doctest::Approx(42.0));
        CHECK_FALSE(res.cancelled);
    }

    auto& dmg_pipe = registry.GetOrCreate<ArenaRuleContext>("battle.damage"_id);
    dmg_pipe.AddRule("scale_bonus"_id, sim::RuleStage::Resolve, 10, [](ArenaRuleContext& ctx, bool&) {
        if (const auto bonus = ctx.FindParam("bonus_pct"_id)) {
            ctx.value *= (1.0 + (*bonus / 100.0));
        }
    });

    const usize used_before = arena.Current().Used();
    const std::array<ArenaRuleParam, 1u> params{{{"bonus_pct"_id, 50.0}}};
    const auto res = EvaluateArenaRule(registry, arena, "battle.damage"_id, 100.0, "physical"_id, params);
    CHECK(res.value == doctest::Approx(150.0));
    CHECK_FALSE(res.cancelled);
    CHECK(arena.Current().Used() == used_before);
}

TEST_CASE("packs/base keeps 1:1 retail identity with zero baked-in scaling, 2RN, pity, or regen") {
    const std::filesystem::path packs_root{BOF3_PACKS_DIR};
    const sim::ModScriptSet base_pack = LoadPackScripts("bof3.base", packs_root / "base");

    sim::SimRuntime runtime;
    RegisterLuauRulePipelines(runtime.Rules());
    sim::LuauHost host{runtime};

    const std::array<sim::ModScriptSet, 1u> mods{base_pack};
    REQUIRE(host.RunStage1Data(mods).has_value());
    REQUIRE(host.RunStage2Control(mods).has_value());

    const auto* proto = host.Prototypes().find("bof3_rules", "retail_base");
    REQUIRE(proto != nullptr);
    CHECK(proto->numbers.at("enemy_scaling_pct") == doctest::Approx(0.0));
    CHECK(proto->numbers.at("world_tier") == doctest::Approx(0.0));
    CHECK(proto->numbers.at("turn_regen_pct") == doctest::Approx(0.0));

    CHECK(EvaluateLuauRule(&runtime.Rules(), "battle.enemy_stat"_id, 100.0).value == doctest::Approx(100.0));
    CHECK(EvaluateLuauRule(&runtime.Rules(), "battle.hazard_damage"_id, 100.0).value == doctest::Approx(100.0));
    CHECK(EvaluateLuauRule(&runtime.Rules(), "battle.hit"_id, 80.0).value == doctest::Approx(80.0));
    CHECK(EvaluateLuauRule(&runtime.Rules(), "battle.drop_pity"_id, 5.0).value == doctest::Approx(5.0));
    CHECK(EvaluateLuauRule(&runtime.Rules(), "battle.turn_regen"_id, 50.0).value == doctest::Approx(50.0));
}

TEST_CASE("packs/enhanced_modern applies evicted -10% scaling, WorldTier, 2RN, pity, and regen via Luau") {
    const std::filesystem::path packs_root{BOF3_PACKS_DIR};
    const std::array<sim::ModScriptSet, 2u> mods{
        LoadPackScripts("bof3.base", packs_root / "base"),
        LoadPackScripts("bof3.enhanced_modern", packs_root / "enhanced_modern"),
    };

    sim::SimRuntime runtime;
    RegisterLuauRulePipelines(runtime.Rules());
    sim::LuauHost host{runtime};

    REQUIRE(host.RunStage1Data(mods).has_value());
    REQUIRE(host.RunStage2Control(mods).has_value());

    CHECK(EvaluateLuauRule(&runtime.Rules(), "battle.enemy_stat"_id, 100.0).value == doctest::Approx(90.0));

    const std::array<std::pair<StrView, f64>, 1u> wt_params{{{"world_tier", 2.0}}};
    CHECK(EvaluateLuauRule(&runtime.Rules(), "battle.enemy_stat"_id, 100.0, {}, wt_params).value ==
          doctest::Approx(109.0));
    CHECK(EvaluateLuauRule(&runtime.Rules(), "battle.hazard_damage"_id, 100.0).value == doctest::Approx(90.0));
    CHECK(EvaluateLuauRule(&runtime.Rules(), "battle.hit"_id, 80.0).value == doctest::Approx(92.2));

    const std::array<std::pair<StrView, f64>, 2u> pity_params{{{"misses", 19.0}, {"ceiling", 20.0}}};
    CHECK(EvaluateLuauRule(&runtime.Rules(), "battle.drop_pity"_id, 5.0, {}, pity_params).value ==
          doctest::Approx(100.0));

    const std::array<std::pair<StrView, f64>, 2u> regen_params{{{"max_pool", 500.0}, {"regen_pct", 2.0}}};
    CHECK(EvaluateLuauRule(&runtime.Rules(), "battle.turn_regen"_id, 200.0, {}, regen_params).value ==
          doctest::Approx(210.0));
}

TEST_CASE("bof3_save v1 unification, master-reward persistence, and Audit #31 bounds") {
    CHECK(kWorldSnapshotVersion == 1u);
    CHECK(kObsExtensionVersion == 1u);

    // Master special reward claimed flag survives capture -> OBWS/JSON -> restore.
    bof3::party::PartyRoster roster{};
    bof3::party::Inventory inv{};
    bof3::party::Character ryu{};
    ryu.identity.character_id = 0u;
    ryu.identity.joined = true;
    ryu.base.level = 10;
    ryu.apprenticeship.current_master = bof3::party::MasterId::Bais;
    ryu.apprenticeship.levels_under_master = 3u;
    ryu.apprenticeship.special_reward_claimed = true;
    const auto ryu_id = roster.CreateCharacter(ryu);
    REQUIRE(roster.AddMember(ryu_id, true));
    REQUIRE(roster.SetLeader(ryu_id));

    SaveGame game{};
    CapturePartyRoster(roster, game);
    REQUIRE(game.party.size() == 1u);
    CHECK(game.party[0].master_special_reward_claimed);

    const auto bin = SerializeSaveGame(game);
    CHECK(::core::LoadLe<u32>(bin.data() + 4u) == 1u);
    const auto from_bin = DeserializeSaveGame(bin);
    REQUIRE(from_bin.has_value());
    REQUIRE(from_bin->party.size() == 1u);
    CHECK(from_bin->party[0].master_special_reward_claimed);

    // Reject legacy OBWS version 3 and 2.
    auto old_v3 = bin;
    ::core::StoreLe<u32>(old_v3.data() + 4u, 3u);
    CHECK(DeserializeSaveGame(old_v3).error() == SaveError::UnsupportedVersion);
    auto old_v2 = bin;
    ::core::StoreLe<u32>(old_v2.data() + 4u, 2u);
    CHECK(DeserializeSaveGame(old_v2).error() == SaveError::UnsupportedVersion);

    const auto from_json = FromJSON(ToJSON(game));
    REQUIRE(from_json.has_value());
    REQUIRE(from_json->party.size() == 1u);
    CHECK(from_json->party[0].master_special_reward_claimed);

    bof3::party::PartyRoster restored_roster{};
    bof3::party::Inventory restored_inv{};
    RestorePartyRoster(*from_bin, restored_roster, restored_inv);
    REQUIRE(restored_roster.ActiveCount() == 1u);
    const auto* restored_ryu = restored_roster.Find(restored_roster.active_members[0]);
    REQUIRE(restored_ryu != nullptr);
    CHECK(restored_ryu->apprenticeship.special_reward_claimed);
    CHECK(restored_ryu->apprenticeship.current_master == bof3::party::MasterId::Bais);
    CHECK(restored_ryu->apprenticeship.levels_under_master == 3u);

    // JSON negative fixtures: wrong version, excessive nesting depth, oversized extended_flags_size.
    CHECK(FromJSON(R"({"format":"bof3_save_json","version":3})").error() == SaveError::UnsupportedVersion);
    CHECK(FromJSON(R"({"format":"bof3_save_json","version":2})").error() == SaveError::UnsupportedVersion);
    CHECK(FromJSON(R"({"format":"bof3_save_json"})").error() == SaveError::Malformed);
    CHECK(FromJSON(R"({"format":"bof3_save_json","version":1,"flags":{"extended_flags_size":999999999}})").error() ==
          SaveError::Malformed);
    Str deep_json;
    deep_json.append(40u, '[');
    deep_json.append(40u, ']');
    CHECK(FromJSON(deep_json).error() == SaveError::Malformed);

    // OBWS negative fixture: truncated/inflated payload with valid CRC returns Malformed.
    std::vector<byte> bad_payload(64u, byte{0u});
    std::vector<byte> bad_obws;
    ::core::AppendLe<u32>(bad_obws, kWorldSnapshotMagic);
    ::core::AppendLe<u32>(bad_obws, kWorldSnapshotVersion);
    ::core::AppendLe<u32>(bad_obws, static_cast<u32>(bad_payload.size()));
    ::core::AppendLe<u32>(bad_obws, ::core::Crc32(ByteSpan{bad_payload}));
    bad_obws.insert(bad_obws.end(), bad_payload.begin(), bad_payload.end());
    CHECK(DeserializeSaveGame(bad_obws).error() == SaveError::Malformed);

    // OBS1 u32 length wrap guard in DecodePs1SaveBlock.
    const RetailSaveData sd = MakeSampleRetailSave(24u, 1000u, 5u, 1u);
    auto block = EncodePs1SaveBlock(sd, "BREATH OF FIRE III");
    REQUIRE(block.has_value());
    ::core::StoreLe<u32>(block->data() + kObsExtensionOffset + 0u, kObsExtensionMagic);
    ::core::StoreLe<u32>(block->data() + kObsExtensionOffset + 4u, kObsExtensionVersion);
    ::core::StoreLe<u32>(block->data() + kObsExtensionOffset + 8u, 0xFFFFFFF0u);
    CHECK(DecodePs1SaveBlock(*block).error() == RetailSaveError::ObsTooLarge);
}

TEST_CASE("bof3_save MemoryCardBrowser::LoadCard rejects absent/corrupt .mcr without wiping existing card") {
    MemoryCardBrowser browser{};
    const RetailSaveData sd = MakeSampleRetailSave(24u, 4321u, 10u, 2u);
    REQUIRE(browser.SaveToSelected(sd).has_value());
    const std::vector<byte> original(browser.CardBytes(MemoryCardPort::Port1).begin(),
                                     browser.CardBytes(MemoryCardPort::Port1).end());

    const auto absent = browser.LoadCard(MemoryCardPort::Port1, {});
    REQUIRE_FALSE(absent.has_value());
    CHECK(absent.error() == MemoryCardError::CardNotFound);
    CHECK(browser.LastError(MemoryCardPort::Port1) == MemoryCardError::CardNotFound);
    CHECK(std::memcmp(browser.CardBytes(MemoryCardPort::Port1).data(), original.data(), original.size()) == 0);

    const auto wrong_size = browser.LoadCard(MemoryCardPort::Port1, std::vector<byte>(128u, byte{0u}));
    REQUIRE_FALSE(wrong_size.has_value());
    CHECK(wrong_size.error() == MemoryCardError::InvalidCardSize);
    CHECK(browser.LastError(MemoryCardPort::Port1) == MemoryCardError::InvalidCardSize);
    CHECK(std::memcmp(browser.CardBytes(MemoryCardPort::Port1).data(), original.data(), original.size()) == 0);

    auto corrupt = MakeBlankMemoryCard();
    corrupt[0] = byte{'X'};
    const auto corrupt_res = browser.LoadCard(MemoryCardPort::Port1, corrupt);
    REQUIRE_FALSE(corrupt_res.has_value());
    CHECK(corrupt_res.error() == MemoryCardError::CorruptHeader);
    CHECK(browser.LastError(MemoryCardPort::Port1) == MemoryCardError::CorruptHeader);
    CHECK(std::memcmp(browser.CardBytes(MemoryCardPort::Port1).data(), original.data(), original.size()) == 0);
}

TEST_CASE("Headless Act 1 replay is deterministic and failed mod reload preserves live state") {
    using bof3::field::FieldController;
    using bof3::field::FieldInput;
    using bof3::script::SetupStreamState;
    using bof3::script::SetupStreamVM;
    using bof3::script::SetupTestId;

    // Minimal Act 1 Cedar Woods setup stream: check scenario 0 in area 5, emit setup record, advance scenario to 1.
    const std::vector<u8> act1_stream{
        0xF0u, static_cast<u8>(SetupTestId::IsScenarioEqual), 0u, 0x01u, 0x10u, 0x20u, 0x30u, 0xFEu, 0xF9u, 1u, 0xFFu,
    };

    bof3::FieldMap map{};
    map.width = 12u;
    map.height = 12u;
    map.cell_flags.assign(144u, bof3::CellFlags::None);
    map.corner_heights.assign(144u, {0.0f, 0.0f, 0.0f, 0.0f});

    auto run_act1_replay = [&]() {
        SetupStreamVM vm{};
        SetupStreamState st{};
        st.scenario_id = 0u;
        st.area_id = 5u;
        const auto setup_res = vm.Execute(act1_stream, st);

        FieldController ctrl{0x19970911ULL};
        ctrl.LoadArea(map, Vec3{2.5f, 0.0f, 2.5f}, 5u);
        ctrl.SetEncounterZone(20u, 10u, false);
        for (u32 tick = 0u; tick < 24u; ++tick) {
            FieldInput in{};
            in.move_x = tick < 12u ? 1 : 0;
            in.move_y = tick >= 12u ? 1 : 0;
            (void)ctrl.Tick(map, in);
        }
        return std::pair{setup_res.final_scenario_id, ctrl};
    };

    // Confirm two independent headless Act 1 replays produce bit-identical state.
    const auto [scen_a, ctrl_a] = run_act1_replay();
    const auto [scen_b, ctrl_b] = run_act1_replay();
    CHECK(scen_a == 1u);
    CHECK(scen_a == scen_b);
    CHECK(ctrl_a.Leader().position.x == ctrl_b.Leader().position.x);
    CHECK(ctrl_a.Leader().position.z == ctrl_b.Leader().position.z);
    CHECK(ctrl_a.Leader().facing == ctrl_b.Leader().facing);
    CHECK(ctrl_a.StepCount() == ctrl_b.StepCount());
    CHECK(ctrl_a.EncounterThreshold() == ctrl_b.EncounterThreshold());

    // Live mod baseline paired with the running Act 1 state.
    sim::SimRuntime runtime{};
    RegisterLuauRulePipelines(runtime.Rules());
    sim::LuauHost host{runtime};
    sim::ModScriptSet live_mod{};
    live_mod.mod_id = "act1_live_mod";
    live_mod.control_luau = R"luau(
saves.set("checkpoint", "cedar_woods_entry")
rules.add("battle.enemy_stat", "act1_scaling", "resolve", 10, function(val, cancelled)
    return val * 1.25, cancelled
end)
)luau";
    REQUIRE(host.RunStage2Control(Span<const sim::ModScriptSet>{&live_mod, 1u}).has_value());
    const f64 baseline_stat = EvaluateLuauRule(&runtime.Rules(), "battle.enemy_stat"_id, 100.0).value;
    const u64 baseline_gen = host.ReloadGeneration("act1_live_mod");
    const u64 baseline_save_rev = host.SaveRevision();
    CHECK(baseline_stat == doctest::Approx(125.0));

    // Failed reload (syntax error) must roll back cleanly without mutating live rules or state.
    const auto bad_syntax = host.ReloadMod("act1_live_mod", "rules.add( broken");
    REQUIRE_FALSE(bad_syntax.has_value());
    CHECK(host.ReloadGeneration("act1_live_mod") == baseline_gen);
    CHECK(host.SaveRevision() == baseline_save_rev);
    CHECK(EvaluateLuauRule(&runtime.Rules(), "battle.enemy_stat"_id, 100.0).value == doctest::Approx(baseline_stat));

    // Failed reload (runtime error after partial mutation) must also roll back completely.
    const auto bad_runtime = host.ReloadMod("act1_live_mod", R"luau(
saves.set("checkpoint", "corrupted_state")
rules.add("battle.enemy_stat", "act1_scaling", "resolve", 10, function(val, cancelled)
    return 9999, cancelled
end)
error("simulated reload failure")
)luau");
    REQUIRE_FALSE(bad_runtime.has_value());
    CHECK(host.ReloadGeneration("act1_live_mod") == baseline_gen);
    CHECK(host.SaveRevision() == baseline_save_rev);
    CHECK(EvaluateLuauRule(&runtime.Rules(), "battle.enemy_stat"_id, 100.0).value == doctest::Approx(baseline_stat));
    CHECK(ctrl_a.Leader().position.x == ctrl_b.Leader().position.x);
    CHECK(ctrl_a.StepCount() == ctrl_b.StepCount());
}

} // namespace
