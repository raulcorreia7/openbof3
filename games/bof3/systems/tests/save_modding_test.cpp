#include <bof3/assets/schema/content.hpp>
#include <bof3/story/ids.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/flag_bank.hpp>
#include <bof3/systems/core/play_clock.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/systems/field/controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/equipment.hpp>
#include <bof3/systems/party/growth_table.hpp>
#include <bof3/systems/party/masters.hpp>
#include <bof3/systems/party/party.hpp>
#include <bof3/systems/save/memory_card.hpp>
#include <bof3/systems/save/ps1_save_data.hpp>
#include <bof3/systems/save/world_snapshot.hpp>
#include <bof3/systems/script/setup_stream_vm.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/save/archive.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/vfs/mount.hpp>
#include <engine/core/vfs/packages.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/core/zip/mount.hpp>
#include <engine/core/zip/writer.hpp>
#include <engine/platform/fs/writable_directory.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/runtime.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>

namespace {

using namespace bof3::core;
using namespace bof3::save;
using namespace ::core;
using ::core::literals::operator""_id;

RetailSaveData MakeRetailSave(u16 area_id, u32 zenny, u8 level, u8 hours) {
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
    sd.characters[0].equip = {.weapon = 4u, .shield = 2u, .helmet = 1u, .armor = 3u, .accessories = {5u, 6u}};
    sd.found_genes = 0x0003FFFFu;
    sd.battle_count = 42u;
    FinalizeRetailSaveData(sd);
    return sd;
}

SaveGame MakeRichSave(bool with_battle = true) {
    SaveGame s{};
    s.game_mode = 6u;
    s.return_mode = 5u;
    s.hero_name = "Ryu";
    s.tick_count = 98765u;
    s.save_count = 4u;
    s.play_clock = {.hours = 11u, .minutes = 22u, .seconds = 33u, .thirtieths = 15u};
    s.rng = {.retail_seed = 0x12345678u, .sideband_seed = 0xDEADBEEFCAFEBABEull, .rng_mode = 0u};
    s.config = {.message_speed = 2, .window_style = 3u, .window_clut = 1u, .autorun = true, .widescreen = true};
    s.flags.scenario_rows[0][0] = 0xA5u;
    s.flags.event_flags[5] = 0x3Cu;
    s.flags.chest_flags[2] = 0x0Fu;
    s.flags.found_genes = 0x1234u;
    s.flags.SetExtendedFlag(7u, true);
    s.flags.SetExtendedFlag(128u, true);
    s.flags.SetExtendedFlag(513u, true);
    s.progression = {.chapter = 1u, .battle_count = 17u, .fairy_count = 6};
    s.party.push_back(PartyMember{.character_id = 0u,
                                  .name = "Ryu",
                                  .joined = true,
                                  .active = true,
                                  .is_leader = true,
                                  .level = 14u,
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
                                  .dragon_form_id = 2u});
    s.inventory.zenny = 9876;
    s.inventory.stacks.push_back({.item_id = 1u, .category = 0u, .quantity = 9});
    s.inventory.vital_items = {3u, 7u};
    s.inventory.ability_stock = {14u, 22u};
    s.field = {.area_id = 24u,
               .area_slug = "area024",
               .player_x_fixed = 0x00154000,
               .player_y_fixed = 0x0009C000,
               .camera_angle_12bit = 1024u,
               .encounter_gauge = 180u,
               .actors = {{.actor_id = 5u, .x_fixed = 0x10000, .y_fixed = 0x20000, .facing = 3u}}};
    if (with_battle) {
        s.battle = {.in_battle = true,
                    .encounter_id = 101u,
                    .turn_number = 3u,
                    .turn_queue = {0u, 1u, 2u},
                    .enemies = {{.enemy_id = 12u, .name = "Goblin", .hp = 18, .max_hp = 35, .alive = true}}};
        s.vm = {.scenario_id = 1u,
                .scene_step = 4u,
                .script_vars = {1, -2, 3, 4},
                .vm_pc = 0x48u,
                .vm_call_stack = {0x10u, 0x24u}};
    }
    return s;
}

sim::ModScriptSet LoadPackScripts(StrView id, const std::filesystem::path& dir) {
    sim::ModScriptSet set{};
    set.mod_id = Str{id};
    if (std::filesystem::exists(dir / "scripts/data.luau"))
        set.data_luau = fixtures::ToText(fixtures::ReadHostFile(dir / "scripts/data.luau"));
    if (std::filesystem::exists(dir / "scripts/control.luau"))
        set.control_luau = fixtures::ToText(fixtures::ReadHostFile(dir / "scripts/control.luau"));
    return set;
}

std::shared_ptr<const io::Mount> MakeZipPack(std::initializer_list<std::pair<StrView, StrView>> files) {
    std::vector<io::ZipWriteEntry> entries;
    for (const auto& [p, t] : files)
        entries.push_back({.path = p,
                           .data = ByteSpan{reinterpret_cast<const byte*>(t.data()), t.size()},
                           .compression = io::ZipCompression::Deflate});
    auto zb = io::WriteZipBytes(entries);
    REQUIRE(zb.has_value());
    auto m = io::MakeZipMount(std::make_shared<io::MemorySource>(std::move(*zb)));
    REQUIRE(m.has_value());
    return std::move(*m);
}

Str ReadMountText(const io::Mount& m, StrView p) {
    auto o = m.Open(p);
    if (!o) return {};
    Str s(static_cast<usize>((*o)->size()), '\0');
    if (!s.empty())
        REQUIRE(io::ReadExact(**o, 0u, std::span<byte>{reinterpret_cast<byte*>(s.data()), s.size()}).has_value());
    return s;
}

io::Package ParseManifest(const io::Mount& m) {
    auto parsed = ::core::toml::ParseText(ReadMountText(m, "pack.toml"));
    REQUIRE(parsed.has_value());
    const auto* sec = parsed->GetTable("pack");
    REQUIRE(sec != nullptr);
    io::Package pkg{};
    pkg.id = Str{sec->GetString("id").value()};
    pkg.version = {1u, 0u, 0u};
    if (const auto* a = sec->find("load_after"); a && a->AsArray())
        for (const auto& e : *a->AsArray()) pkg.after.emplace_back(e.AsString().value());
    return pkg;
}

sim::ModScriptSet ReadZipScripts(StrView id, const io::Mount& m) {
    sim::ModScriptSet set{};
    set.mod_id = Str{id};
    set.data_luau = ReadMountText(m, "scripts/data.luau");
    set.data_updates_luau = ReadMountText(m, "scripts/data-updates.luau");
    set.data_final_fixes_luau = ReadMountText(m, "scripts/data-final-fixes.luau");
    set.control_luau = ReadMountText(m, "scripts/control.luau");
    return set;
}

TEST_CASE("bof3_save: RetailSaveData, .mcr OBS1 round-trip, MemoryCardBrowser, and error isolation") {
    RetailSaveData sd = MakeRetailSave(24u, 7777u, 12u, 5u);
    CHECK((sizeof(RetailSaveData) == 0x10B0u && VerifyRetailSaveChecksum(sd)));
    auto bad_sd = sd;
    bad_sd.zenny += 1u;
    CHECK_FALSE(VerifyRetailSaveChecksum(bad_sd));

    auto card = MakeBlankMemoryCard();
    REQUIRE(ValidateMemoryCard(card));
    const ObsExtension obs{.version = kObsExtensionVersion,
                           .flags = 5u,
                           .active_mod_hash = 0xCAFEBABE12345678ull,
                           .sideband_rng_seed = 987654u,
                           .area_slug = "area024",
                           .hero_full_name = "Ryu",
                           .enabled_mods = {"base", "enhanced_modern"}};
    REQUIRE(WriteRetailSaveToCard(card, 1u, sd, "BREATH OF FIRE III", &obs).value_or(0u) == 1u);
    const auto slots = InspectMemoryCard(card, MemoryCardPort::Port1);
    CHECK((ValidateMemoryCard(card) && (*slots)[0].occupied && (*slots)[0].is_bof3_save && (*slots)[0].has_obs &&
           (*slots)[0].filename == "BASCUS-94228BOF300" && (*slots)[0].summary.level == 12u));
    const auto dec = ReadRetailSaveFromCard(card, 1u);
    CHECK((dec.has_value() && dec->header.magic[0] == 'S' && std::memcmp(&dec->data, &sd, sizeof(sd)) == 0 &&
           dec->obs && dec->obs->active_mod_hash == obs.active_mod_hash && dec->obs->enabled_mods.size() == 2u));
    const auto ret_only = DecodePs1SaveBlock(ByteSpan{card.data() + kPs1MemCardBlockBytes, kRetailSaveFileSize});
    CHECK((ret_only.has_value() && !ret_only->obs.has_value() && ret_only->data.zenny == 7777u));

    MemoryCardBrowser br{};
    for (u32 s : {1u, 7u, 15u}) {
        br.SelectSlot(s);
        REQUIRE(br.SaveToSelected(MakeRetailSave(static_cast<u16>(s), s * 100u, static_cast<u8>(s), 1u)).has_value());
    }
    br.TogglePort();
    CHECK(br.ActivePort() == MemoryCardPort::Port2);
    for (u32 s : {1u, 10u, 15u}) {
        br.SelectSlot(s);
        REQUIRE(br.SaveToSelected(MakeRetailSave(static_cast<u16>(100u + s), s * 500u, static_cast<u8>(20u + s), 2u))
                    .has_value());
    }
    br.SelectSlot(15u);
    CHECK((br.LoadFromSelected()->data.area_id == 115u && br.SelectedSlotInfo().filename == "BASCUS-94228BOF314"));
    br.SelectPort(MemoryCardPort::Port1);
    br.SelectSlot(15u);
    CHECK(br.LoadFromSelected()->data.area_id == 15u);
    br.SelectSlot(7u);
    REQUIRE(br.DeleteSelected().has_value());
    CHECK_FALSE(br.SelectedSlotInfo().occupied);
    br.SelectSlot(1u);
    br.MoveCursor(-1);
    CHECK(br.SelectedSlot() == 15u);

    // LoadCard rejects absent/wrong-size/corrupt without wiping existing card.
    const std::vector<byte> orig(br.CardBytes(MemoryCardPort::Port1).begin(),
                                 br.CardBytes(MemoryCardPort::Port1).end());
    CHECK((br.LoadCard(MemoryCardPort::Port1, {}).error() == MemoryCardError::CardNotFound &&
           br.LoadCard(MemoryCardPort::Port1, std::vector<byte>(128u)).error() == MemoryCardError::InvalidCardSize));
    auto cor = MakeBlankMemoryCard();
    cor[0] = byte{'X'};
    CHECK((br.LoadCard(MemoryCardPort::Port1, cor).error() == MemoryCardError::CorruptHeader &&
           std::memcmp(br.CardBytes(MemoryCardPort::Port1).data(), orig.data(), orig.size()) == 0));

    // Untouched 128 KiB card byte-exact identity (foreign block + unused frame padding), atomic Copy/Move/Swap,
    // invalid-index rollback, and retail export loss analysis.
    auto custom_card = MakeBlankMemoryCard();
    constexpr usize kUnusedPaddingOffset = 40u * kPs1MemCardFrameSize;
    constexpr usize kForeignSlot = 12u;
    for (usize i = 0u; i < kPs1MemCardFrameSize; ++i) {
        custom_card[kUnusedPaddingOffset + i] = static_cast<byte>((i * 13u + 7u) & 0xFFu);
    }
    // Place a synthetic foreign game block in slot 12 with valid XOR checksum.
    {
        MutByteSpan fdir{custom_card.data() + kForeignSlot * kPs1MemCardFrameSize, kPs1MemCardFrameSize};
        std::ranges::fill(fdir, byte{0u});
        ::core::StoreLe<u32>(fdir.data(), 0x51u);
        ::core::StoreLe<u32>(fdir.data() + 4u, static_cast<u32>(kPs1MemCardBlockBytes));
        ::core::StoreLe<u16>(fdir.data() + 8u, 0xFFFFu);
        constexpr StrView kForeignName = "BASLUS-00001OTHER";
        std::memcpy(fdir.data() + 10u, kForeignName.data(), kForeignName.size());
        u8 fxor = 0u;
        for (usize i = 0u; i + 1u < kPs1MemCardFrameSize; ++i) fxor ^= static_cast<u8>(fdir[i]);
        fdir[kPs1MemCardFrameSize - 1u] = byte{fxor};
        for (usize i = 0u; i < kPs1MemCardBlockBytes; ++i) {
            custom_card[kForeignSlot * kPs1MemCardBlockBytes + i] = static_cast<byte>((i * 29u + 3u) & 0xFFu);
        }
    }
    REQUIRE(WriteRetailSaveToCard(custom_card, 1u, MakeRetailSave(24u, 1111u, 9u, 3u)).has_value());
    REQUIRE(WriteRetailSaveToCard(custom_card, 2u, MakeRetailSave(30u, 2222u, 15u, 6u)).has_value());

    const std::vector<byte> foreign_dir_snap(custom_card.begin() + kForeignSlot * kPs1MemCardFrameSize,
                                             custom_card.begin() + (kForeignSlot + 1u) * kPs1MemCardFrameSize);
    const std::vector<byte> foreign_blk_snap(custom_card.begin() + kForeignSlot * kPs1MemCardBlockBytes,
                                             custom_card.begin() + (kForeignSlot + 1u) * kPs1MemCardBlockBytes);
    const std::vector<byte> padding_snap(custom_card.begin() + kUnusedPaddingOffset,
                                         custom_card.begin() + kUnusedPaddingOffset + kPs1MemCardFrameSize);

    MemoryCardBrowser atomic_br{};
    REQUIRE(atomic_br.LoadCard(MemoryCardPort::Port1, custom_card).has_value());
    CHECK(std::memcmp(atomic_br.CardBytes(MemoryCardPort::Port1).data(), custom_card.data(), kPs1MemCardSize) == 0);

    // Copy slot 1 -> slot 3, Move slot 3 -> slot 4, Swap slot 1 <-> slot 2.
    REQUIRE(atomic_br.CopySlot(1u, 3u).has_value());
    atomic_br.SelectSlot(3u);
    CHECK(atomic_br.LoadFromSelected()->data.zenny == 1111u);
    REQUIRE(atomic_br.MoveSlot(3u, 4u).has_value());
    atomic_br.SelectSlot(3u);
    CHECK_FALSE(atomic_br.SelectedSlotInfo().occupied);
    atomic_br.SelectSlot(4u);
    CHECK(atomic_br.LoadFromSelected()->data.zenny == 1111u);
    REQUIRE(atomic_br.SwapSlots(1u, 2u).has_value());
    atomic_br.SelectSlot(1u);
    CHECK(atomic_br.LoadFromSelected()->data.zenny == 2222u);
    atomic_br.SelectSlot(2u);
    CHECK(atomic_br.LoadFromSelected()->data.zenny == 1111u);

    // Foreign block and unused padding remain byte-for-byte untouched.
    const ByteSpan after_ops = atomic_br.CardBytes(MemoryCardPort::Port1);
    CHECK((std::memcmp(after_ops.data() + kForeignSlot * kPs1MemCardFrameSize, foreign_dir_snap.data(),
                       foreign_dir_snap.size()) == 0 &&
           std::memcmp(after_ops.data() + kForeignSlot * kPs1MemCardBlockBytes, foreign_blk_snap.data(),
                       foreign_blk_snap.size()) == 0 &&
           std::memcmp(after_ops.data() + kUnusedPaddingOffset, padding_snap.data(), padding_snap.size()) == 0));

    // Invalid slot indices roll back without mutating a single byte.
    const std::vector<byte> before_invalid(after_ops.begin(), after_ops.end());
    CHECK((atomic_br.CopySlot(0u, 5u).error() == MemoryCardError::InvalidSlot &&
           atomic_br.CopySlot(1u, 16u).error() == MemoryCardError::InvalidSlot &&
           atomic_br.MoveSlot(3u, 5u).error() == MemoryCardError::SlotEmpty &&
           atomic_br.SwapSlots(1u, 0u).error() == MemoryCardError::InvalidSlot &&
           atomic_br.SwapSlots(16u, 2u).error() == MemoryCardError::InvalidSlot));
    CHECK(std::memcmp(atomic_br.CardBytes(MemoryCardPort::Port1).data(), before_invalid.data(), kPs1MemCardSize) == 0);

    // Export loss analysis against PS1 binary field widths (u16 HP/AP, u32 currency, 3 active party slots).
    const auto clean_loss = AnalyzeRetailExportLosses(std::numeric_limits<u16>::max(), std::numeric_limits<u16>::max(),
                                                      std::numeric_limits<u32>::max(), 3u, 0u);
    CHECK((!clean_loss.has_losses && clean_loss.truncated_stats == 0u && clean_loss.truncated_items == 0u &&
           clean_loss.truncated_slots == 0u));
    const auto heavy_loss =
        AnalyzeRetailExportLosses(i64{std::numeric_limits<u16>::max()} + 1, i64{std::numeric_limits<u16>::max()} + 1,
                                  i64{std::numeric_limits<u32>::max()} + 1, 5u, 4u);
    CHECK((heavy_loss.has_losses && heavy_loss.truncated_stats == 3u && heavy_loss.truncated_items == 4u &&
           heavy_loss.truncated_slots == 2u));
}

TEST_CASE("Retail story IDs select the matching field, party and boss archives") {
    using namespace bof3::story;
    CHECK(Id(Area::DaunaMineWorker) == 2u);
    CHECK(Id(Area::DaunaMineWhelp) == 24u);
    CHECK(Id(Area::DaunaMineZombieDragon) == 108u);
    CHECK(Id(Area::EndGameSave) == 199u);
    CHECK(Id(PartyPreset::YoungRyuTeepoRei) == 0x034u);
    CHECK(Id(PartyPreset::AdultCore) == 0x278u);
    CHECK(Id(StoryFlag::ClearSaveComplete) == 146u);
    constexpr std::array encounters{Encounter::GaryMogu,
                                    Encounter::NueMountGlaus,
                                    Encounter::NueCave,
                                    Encounter::MinerEngineer,
                                    Encounter::EngineerForeman,
                                    Encounter::MinerForeman,
                                    Encounter::WorkerOperator,
                                    Encounter::Torast,
                                    Encounter::Kassen,
                                    Encounter::Galtel,
                                    Encounter::Doksen,
                                    Encounter::Amalgam,
                                    Encounter::BalioSunderCapture,
                                    Encounter::Rocky,
                                    Encounter::Pooch,
                                    Encounter::BalioSunderRescue,
                                    Encounter::Mutant,
                                    Encounter::ContestClaw,
                                    Encounter::ContestCawer,
                                    Encounter::ContestPatrio,
                                    Encounter::ContestEmitai,
                                    Encounter::ContestGarr,
                                    Encounter::Bully,
                                    Encounter::Stallion,
                                    Encounter::BeydTraining1,
                                    Encounter::BeydTraining2,
                                    Encounter::BeydZigDuel,
                                    Encounter::Gazer,
                                    Encounter::Dolphin,
                                    Encounter::Gisshan,
                                    Encounter::GarrAngelTower,
                                    Encounter::DragonZombie,
                                    Encounter::Weretiger,
                                    Encounter::Mikba,
                                    Encounter::Gaist,
                                    Encounter::Angler,
                                    Encounter::Elder,
                                    Encounter::Ammonite,
                                    Encounter::Sample1,
                                    Encounter::Sample2,
                                    Encounter::Sample3,
                                    Encounter::Sample4,
                                    Encounter::Sample5,
                                    Encounter::Sample6,
                                    Encounter::Sample7,
                                    Encounter::Sample8,
                                    Encounter::Sample9,
                                    Encounter::Sample10,
                                    Encounter::Manmo,
                                    Encounter::Chimera,
                                    Encounter::Arwan,
                                    Encounter::DragonLord,
                                    Encounter::HugeSlug,
                                    Encounter::Shroom,
                                    Encounter::Myria};
    static_assert(encounters.size() == 55u);
    for (usize i = 0; i < encounters.size(); ++i) CHECK(Id(encounters[i]) == i + 1u);
    CHECK(Encounter::Nue == Encounter::Boss003);
    CHECK(Encounter::TeepoDragonLord == Encounter::Boss052);
}

TEST_CASE("Retail saves preserve every payload byte and map entry Y to the native ground Z") {
    auto sd = MakeRetailSave(24u, 50u, 2u, 12u);
    sd.entry_y = 0xFFFC8000u;
    sd.scene_state[0] = 15u;
    sd.scene_state[5] = 2u;
    sd.fairy_jobs[59].progress_anchor = 0x12345678u;
    sd.inventory_ids[2][83] = 11u;
    sd.inventory_counts[2][83] = 5u;
    sd.characters[6].character_id = 6u;
    sd.characters[6].level = 15u;
    sd.characters[6].abilities.attack[3] = 22u;
    sd.pad_103C[3] = 0xA5u;
    FinalizeRetailSaveData(sd);
    const auto bytes = ByteSpan{reinterpret_cast<const byte*>(&sd), sizeof(sd)};
    auto game = MemoryCardFormat::ImportPs1Block(bytes);
    REQUIRE(game);
    CHECK(game->field.player_y_fixed == 0);
    CHECK(game->field.player_z_fixed == -229376);
    CHECK(game->vm.scenario_id == 15u);
    CHECK(game->vm.scene_substep == 2u);
    const auto restored = Load(*Save(*game));
    REQUIRE(restored);
    CHECK(std::ranges::equal(*MemoryCardFormat::ExportRawPs1Block(*restored), bytes));
    game->party.back().hp = 71;
    sd.characters[6].hp = 71u;
    game->field.player_y_fixed = 0x8000;
    game->field.player_z_fixed = 0x158000;
    sd.entry_y = 0x158000u;
    FinalizeRetailSaveData(sd);
    CHECK(std::ranges::equal(*MemoryCardFormat::ExportRawPs1Block(*game), bytes));
}

TEST_CASE("Native archives persist wide IDs, clocks, flag variables and uncatalogued inventory on disk") {
    fixtures::TemporaryDirectory dir;
    constexpr StrView path = "slots/slot65537.obsv";
    const auto mount = platform::WritableDirectory::OpenRoot(dir.Path());
    REQUIRE(mount);
    SlotStorage slots;
    slots.Bind(*mount);
    CHECK(slots.ReadFile(path).error() == SaveError::SlotNotFound);
    SaveGame game = MakeRichSave();
    bof3::core::PlayClock::State clock{};
    clock.play_clock.hours = u64{1} << 34u;
    clock.celerity_timer.seconds = 8u;
    clock.bonebreak_timer.minutes = 7u;
    Flags flags;
    flags.SetVar(5u, -18);
    flags.Set(0x0F18u);
    flags.Set(146u);
    game.rng.world_state = {7u, 8u, 9u, 10u};
    game.rng.battle_state = {11u, 12u, 13u, 14u};
    CaptureFlagsAndClock(flags, clock, nullptr, game);
    game.party[0].equip_slots[0] = 0x123456u;
    game.party[0].learned_abilities = {0x12345u};
    game.field.area_id = 0x23456u;
    game.battle.encounter_id = 0x34567u;
    game.vm.scenario_id = 0x45678u;
    bof3::party::Inventory inv;
    inv.vital_items = {4u, 0x10001u};
    const i64 quantity = i64{1} << 37u;
    REQUIRE(bof3::party::AddStack(inv, "mod.ore"_id, quantity) == quantity);
    CaptureInventory(inv, nullptr, game);
    REQUIRE(slots.WriteFile(path, game));
    game.hero_name = "Rei";
    REQUIRE(slots.WriteFile(path, game));
    SlotStorage reopened;
    reopened.Bind(*mount);
    auto loaded = reopened.ReadFile(path);
    REQUIRE(loaded);
    CHECK(*loaded == game);
    CHECK(*FromJSON(ToJSON(game)) == game);
    bof3::core::PlayClock::State resumed{};
    Flags restored;
    RestoreFlagsAndClock(*loaded, restored, resumed);
    CHECK(resumed == clock);
    CHECK(restored.Var(5u) == -18);
    CHECK(loaded->flags.scenario_rows[15][3] == 1u);
    CHECK((loaded->flags.event_flags[18] & 4u) != 0u);
    reopened.Resume(*loaded);
    SaveGame next;
    reopened.CaptureRetainedData(next);
    RestoreFlagsAndClock(next, restored, resumed);
    CHECK(restored.Test(0x0F18u));
    CHECK(restored.Test(146u));
    CHECK(next.inventory.ability_stock == game.inventory.ability_stock);
    bof3::party::Inventory items;
    RestoreInventory(*loaded, items);
    CHECK(bof3::party::StackCount(items, "mod.ore"_id) == quantity);
    CHECK(items.vital_items == inv.vital_items);
    REQUIRE((*mount)->Replace(path, ByteSpan{}));
    CHECK_FALSE(slots.ReadFile(path));
}

TEST_CASE("bof3_save: SaveGame OBWS/OBSV/JSON/MCR/RawPs1 round-trip, master reward, and negative bounds") {
    const SaveGame rich = MakeRichSave(true);
    const auto bin = SerializeSaveGame(rich);
    const auto rest = DeserializeSaveGame(bin);
    CHECK((rest.has_value() && *rest == rich && rest->flags.TestExtendedFlag(513u) &&
           !rest->flags.TestExtendedFlag(127u)));
    auto bad_crc = bin;
    bad_crc.back() ^= byte{0xFFu};
    CHECK((DeserializeSaveGame(bad_crc).error() == SaveError::ChecksumMismatch &&
           DeserializeSaveGame(ByteSpan{bin.data(), 8u}).error() == SaveError::Truncated));

    const SaveGame arch = MakeRichSave(false);
    io::MemorySaveSlotStore store{"player1"};
    REQUIRE(ArchiveFormat::SaveToSlot(store, "slot_main", arch, "Cedar Woods").has_value());
    CHECK(*ArchiveFormat::LoadFromSlot(store, "slot_main") == arch);
    const auto legacy = FromJSON(R"({"version":1,"play_clock":{"hours":83},"party":[{"equip_slots":[32,65535]}]})");
    REQUIRE(legacy);
    REQUIRE(legacy->party.size() == 1u);
    CHECK(legacy->party.front().equip_slots == std::vector<u32>{32u, 65535u});
    CHECK(legacy->play_clock.hours == 83u);
    const Str js = ToJSON(arch);
    CHECK((js.find("\"hero_name\":\"Ryu\"") != Str::npos && *FromJSON(js) == arch));
    const auto obsv = Save(arch, Format::Archive);
    const auto obws = Save(arch, Format::Binary);
    const auto jbytes = Save(arch, Format::Json);
    CHECK(((*obsv)[0] == byte{'O'} && (*obsv)[3] == byte{'V'} && *Load(*obsv) == arch && *Load(*obws) == arch &&
           *Load(*jbytes) == arch));
    const auto mcr = MemoryCardFormat::ExportMemoryCard(arch, 1u, "BREATH OF FIRE III");
    const auto raw = Save(arch, Format::RawPs1Block);
    CHECK((mcr->size() == kPs1MemCardSize && Load(*mcr)->inventory.zenny == 9876 && Load(*mcr)->party[0].level == 14u &&
           raw->size() == kRetailSaveBlockSize && Load(*raw)->field.area_id == 24u));

    // Master rewards survive both codecs. Reject unsupported revisions and malformed payloads.
    CHECK((kWorldSnapshotVersion == 2u && kObsExtensionVersion == 1u));
    bof3::party::PartyRoster pr{};
    bof3::party::Inventory pi{};
    bof3::party::Character ryu{};
    ryu.identity = {.character_id = 0u, .joined = true};
    ryu.base.level = 10;
    ryu.apprenticeship = {
        .current_master = bof3::party::MasterId::Bais, .levels_under_master = 3u, .special_reward_claimed = true};
    const auto rid = pr.CreateCharacter(ryu);
    REQUIRE((pr.AddMember(rid, true) && pr.SetLeader(rid)));
    SaveGame mg{};
    CapturePartyRoster(pr, mg);
    const auto mbin = SerializeSaveGame(mg);
    CHECK((::core::LoadLe<u32>(mbin.data() + 4u) == kWorldSnapshotVersion &&
           DeserializeSaveGame(mbin)->party[0].master_special_reward_claimed &&
           FromJSON(ToJSON(mg))->party[0].master_special_reward_claimed));
    bof3::party::PartyRoster rr{};
    bof3::party::Inventory ri{};
    RestorePartyRoster(*DeserializeSaveGame(mbin), rr, ri);
    CHECK(rr.Find(rr.active_members[0])->apprenticeship.special_reward_claimed);
    for (u32 bad_v : {0u, 3u}) {
        auto ov = mbin;
        ::core::StoreLe<u32>(ov.data() + 4u, bad_v);
        CHECK(DeserializeSaveGame(ov).error() == SaveError::UnsupportedVersion);
    }
    CHECK((FromJSON(R"({"format":"bof3_save_json","version":3})").error() == SaveError::UnsupportedVersion &&
           FromJSON(R"({"format":"bof3_save_json"})").error() == SaveError::Malformed &&
           FromJSON(R"({"format":"bof3_save_json","version":1,"flags":{"extended_flags_size":1073741824}})").error() ==
               SaveError::Malformed &&
           FromJSON(Str(40u, '[') + Str(40u, ']')).error() == SaveError::Malformed));
    std::vector<byte> bad_pl(64u);
    std::vector<byte> bad_obws;
    ::core::AppendLe<u32>(bad_obws, kWorldSnapshotMagic);
    ::core::AppendLe<u32>(bad_obws, kWorldSnapshotVersion);
    ::core::AppendLe<u32>(bad_obws, 64u);
    ::core::AppendLe<u32>(bad_obws, ::core::Crc32(ByteSpan{bad_pl}));
    bad_obws.insert(bad_obws.end(), bad_pl.begin(), bad_pl.end());
    CHECK(DeserializeSaveGame(bad_obws).error() == SaveError::Malformed);
    auto blk = EncodePs1SaveBlock(MakeRetailSave(24u, 1000u, 5u, 1u), "BREATH OF FIRE III");
    ::core::StoreLe<u32>(blk->data() + kObsExtensionOffset + 0u, kObsExtensionMagic);
    ::core::StoreLe<u32>(blk->data() + kObsExtensionOffset + 4u, kObsExtensionVersion);
    ::core::StoreLe<u32>(blk->data() + kObsExtensionOffset + 8u, 0xFFFFFFF0u);
    CHECK(DecodePs1SaveBlock(*blk).error() == RetailSaveError::ObsTooLarge);
}

TEST_CASE("RulePipelines, packs/base vs packs/enhanced_modern, and deterministic Act 1 replay + reload rollback") {
    REQUIRE(kAllRulePipelines.size() == 26u);
    sim::RulePipelineRegistry reg;
    FrameArena arena;
    RegisterArenaRulePipelines(reg);
    for (StrView n : kAllRulePipelines)
        CHECK(EvaluateArenaRule(reg, arena, StrID{n}, 42.0).value == doctest::Approx(42.0));
    reg.GetOrCreate<ArenaRuleContext>("battle.damage"_id)
        .AddRule("scale"_id, sim::RuleStage::Resolve, 10, [](ArenaRuleContext& c, bool&) {
            if (auto b = c.FindParam("bonus_pct"_id)) c.value *= (1.0 + (*b / 100.0));
        });
    const usize used0 = arena.Current().Used();
    const std::array<ArenaRuleParam, 1u> params{{{"bonus_pct"_id, 50.0}}};
    CHECK((EvaluateArenaRule(reg, arena, "battle.damage"_id, 100.0, "physical"_id, params).value ==
               doctest::Approx(150.0) &&
           arena.Current().Used() == used0));

    // packs/base identity vs packs/enhanced_modern rules.
    const std::filesystem::path proot{BOF3_PACKS_DIR};
    const auto base_p = LoadPackScripts("bof3.base", proot / "base");
    const auto enh_p = LoadPackScripts("bof3.enhanced_modern", proot / "enhanced_modern");
    {
        sim::SimRuntime rt;
        RegisterLuauRulePipelines(rt.Rules());
        sim::LuauHost h{rt};
        const std::array<sim::ModScriptSet, 1u> ms{base_p};
        REQUIRE((h.RunStage1Data(ms).has_value() && h.RunStage2Control(ms).has_value()));
        CHECK((EvaluateLuauRule(&rt.Rules(), "battle.enemy_stat"_id, 100.0).value == doctest::Approx(100.0) &&
               EvaluateLuauRule(&rt.Rules(), "battle.hit"_id, 80.0).value == doctest::Approx(80.0)));
    }
    {
        sim::SimRuntime rt;
        RegisterLuauRulePipelines(rt.Rules());
        sim::LuauHost h{rt};
        const std::array<sim::ModScriptSet, 2u> ms{base_p, enh_p};
        REQUIRE((h.RunStage1Data(ms).has_value() && h.RunStage2Control(ms).has_value()));
        const std::array<std::pair<StrView, f64>, 1u> wt{{{"world_tier", 2.0}}};
        const std::array<std::pair<StrView, f64>, 2u> pity{{{"misses", 19.0}, {"ceiling", 20.0}}};
        const std::array<std::pair<StrView, f64>, 2u> regp{{{"max_pool", 500.0}, {"regen_pct", 2.0}}};
        CHECK((EvaluateLuauRule(&rt.Rules(), "battle.enemy_stat"_id, 100.0).value == doctest::Approx(90.0) &&
               EvaluateLuauRule(&rt.Rules(), "battle.enemy_stat"_id, 100.0, {}, wt).value == doctest::Approx(109.0) &&
               EvaluateLuauRule(&rt.Rules(), "battle.hazard_damage"_id, 100.0).value == doctest::Approx(90.0) &&
               EvaluateLuauRule(&rt.Rules(), "battle.hit"_id, 80.0).value == doctest::Approx(92.2) &&
               EvaluateLuauRule(&rt.Rules(), "battle.drop_pity"_id, 5.0, {}, pity).value == doctest::Approx(100.0) &&
               EvaluateLuauRule(&rt.Rules(), "battle.turn_regen"_id, 200.0, {}, regp).value == doctest::Approx(210.0)));
    }

    // Deterministic Act 1 replay + failed reload rollback.
    bof3::FieldMap map{};
    map.width = 12u;
    map.height = 12u;
    map.corner_heights.assign(144u, {0, 0, 0, 0});
    map.cell_flags.assign(144u, bof3::CellFlags::None);
    const std::vector<u8> stream{0xF0u, static_cast<u8>(bof3::script::SetupTestId::IsScenarioEqual),
                                 0u,    1u,
                                 0x10u, 0x20u,
                                 0x30u, 0xFEu,
                                 0xF9u, 1u,
                                 0xFFu};
    auto run_replay = [&] {
        bof3::script::SetupStreamState st{.scenario_id = 0u, .area_id = 5u};
        const u8 fin = bof3::script::SetupStreamVM{}.Execute(stream, st).final_scenario_id;
        bof3::field::FieldController c{0x19970911ULL};
        c.LoadArea(map, {2.5f, 0.0f, 2.5f}, 5u);
        c.SetEncounterZone(20u, 10u, false);
        for (u32 t = 0u; t < 24u; ++t) (void)c.Tick(map, {.move_x = t < 12u ? 1 : 0, .move_y = t >= 12u ? 1 : 0});
        return std::pair{fin, c};
    };
    const auto [sa, ca] = run_replay();
    const auto [sb, cb] = run_replay();
    CHECK(
        (sa == 1u && sa == sb && ca.Leader().position.x == cb.Leader().position.x && ca.StepCount() == cb.StepCount()));

    sim::SimRuntime rt{};
    RegisterLuauRulePipelines(rt.Rules());
    sim::LuauHost host{rt};
    sim::ModScriptSet live{};
    live.mod_id = "act1_live";
    live.control_luau = R"(
saves.set("checkpoint", "cedar_woods")
rules.add("battle.enemy_stat", "s", "resolve", 10, function(v, c) return v * 1.25, c end)
)";
    REQUIRE(host.RunStage2Control(Span<const sim::ModScriptSet>{&live, 1u}).has_value());
    const u64 gen0 = host.ReloadGeneration("act1_live");
    const u64 rev0 = host.SaveRevision();
    CHECK_FALSE(host.ReloadMod("act1_live", "rules.add( broken").has_value());
    CHECK_FALSE(host.ReloadMod("act1_live", R"(saves.set("checkpoint","bad") error("boom"))").has_value());
    CHECK((host.ReloadGeneration("act1_live") == gen0 && host.SaveRevision() == rev0 &&
           EvaluateLuauRule(&rt.Rules(), "battle.enemy_stat"_id, 100.0).value == doctest::Approx(125.0)));
}

TEST_CASE("E2E two-pack zip PrototypeDb hydration, atomic control rollback, and pack removal old-save safety") {
    using namespace bof3::battle;
    using namespace bof3::menu;
    using namespace bof3::party;

    bof3::GameContent retail{};
    retail.abilities.push_back(bof3::Ability{.name = "Flare",
                                             .id = 1u,
                                             .cost = 4u,
                                             .power = 24u,
                                             .elements = 1u,
                                             .type = 0u,
                                             .flags = 0u,
                                             .ability_flags = 0u});
    retail.items = {
        bof3::Item{.name = "Herb",
                   .id = 1u,
                   .category = 0u,
                   .price = 10,
                   .pwr = 0,
                   .def = 0,
                   .agl = 0,
                   .effect = 1u,
                   .magnitude = 50u},
        bof3::Item{.name = "Iron Sword",
                   .id = 2u,
                   .category = 1u,
                   .price = 120,
                   .pwr = 14,
                   .def = 0,
                   .agl = 0,
                   .slot = static_cast<u32>(bof3::party::EquipSlot::Weapon),
                   .eligible = 1u},
    };
    retail.stores.push_back({.slots = {{0u, 1u}, {1u, 2u}}});
    retail.enemy_catalog.push_back(bof3::Enemy{
        .name = "Goblin", .id = 10u, .hp = 45, .pwr = 10, .def = 4, .agl = 7, .xp = 12, .money = 20, .level = 3u});
    sim::PrototypeRecord gr{};
    gr.category = "growth";
    gr.id = "ryu_2";
    gr.numbers = {{"exp", 100}, {"step", 100}, {"hp", 10}, {"ap", 3}, {"pwr", 2}, {"def", 2}, {"agl", 1}, {"intel", 1}};
    retail.Catalog().Upsert(std::move(gr));

    SaveGame pre_save{.hero_name = "Ryu"};
    pre_save.inventory.zenny = 2000;
    pre_save.inventory.stacks.push_back({.item_id = 1u, .category = 0u, .quantity = 3});
    pre_save.party.push_back({.character_id = 0u,
                              .name = "Ryu",
                              .joined = true,
                              .active = true,
                              .is_leader = true,
                              .level = 6u,
                              .exp = 500u,
                              .hp = 70,
                              .max_hp = 80,
                              .ap = 30,
                              .max_ap = 30,
                              .power = 18,
                              .defense = 12,
                              .agility = 10,
                              .intelligence = 15,
                              .equip_slots = {2u},
                              .learned_abilities = {1u}});
    const auto pre_bytes = SerializeSaveGame(pre_save);

    sim::PrototypeDb baseline{};
    StableIdRegistry base_ids{};
    SeedRetailPrototypes(&retail, baseline, &base_ids);

    const auto pack_a = MakeZipPack({
        {"pack.toml", "[pack]\nid = \"pack_a\"\nversion = \"1.0.0\"\n"},
        {"scripts/data.luau", R"(
assert(data.patch("ability","ability_1",{power=60,ap_cost=2}))
assert(data.patch("item","item_1",{price=25,magnitude=120}))
assert(data.patch("equipment","equip_2",{price=250,pwr_bonus=35}))
assert(data.patch("enemy","enemy_10",{hp=180,pwr=25}))
assert(data.patch("dragon_gene","flame",{ap_cost=6}))
assert(data.patch("master","bunyan",{pwr_mod=4}))
assert(data.patch("growth","ryu_2",{hp=24,pwr=5}))
data.extend({
    {type="ability",id="pack_a:solar_flare",name="Solar Flare",ap_cost=6,power=85,elements=1},
    {type="item",id="pack_a:sun_elixir",name="Sun Elixir",category=0,price=300,magnitude=250},
    {type="equipment",id="pack_a:solar_blade",name="Solar Blade",category=1,slot=0,eligible=1,price=800,pwr_bonus=50},
    {type="enemy",id="pack_a:ember_wisp",name="Ember Wisp",hp=140,pwr=22,def=8,agl=14,level=7},
})
assert(data.patch("shop","shop_0",{stock_count=4,category_0=0,item_0=1,category_1=1,item_1=2,category_2=0,item_2="pack_a:sun_elixir",category_3=1,item_3="pack_a:solar_blade"}))
)"},
        {"scripts/control.luau",
         R"(rules.add("battle.enemy_stat","pa","resolve",10,function(v,c) return v*1.1,c end))"},
    });
    const auto pack_b = MakeZipPack({
        {"pack.toml", "[pack]\nid = \"pack_b\"\nversion = \"1.0.0\"\nload_after = [\"pack_a\"]\n"},
        {"scripts/data-updates.luau", R"(
assert(data.patch("ability","ability_1",{power=90,ap_cost=3}))
assert(data.patch("ability","pack_a:solar_flare",{power=120,ap_cost=8}))
assert(data.patch("equipment","pack_a:solar_blade",{pwr_bonus=75,price=950}))
assert(data.patch("dragon_gene","flame",{ap_cost=8}))
assert(data.patch("master","bunyan",{pwr_mod=6}))
data.extend({
    {type="item",id="pack_b:moon_tonic",name="Moon Tonic",category=0,price=500,magnitude=400},
    {type="ability",id="pack_b:lunar_beam",name="Lunar Beam",ap_cost=9,power=110,elements=2},
})
)"},
        {"scripts/control.luau", R"(saves.set("pack_b_loaded","yes"))"},
    });

    const auto plan = io::PlanPackages({ParseManifest(*pack_b), ParseManifest(*pack_a)});
    REQUIRE((plan.has_value() && plan->size() == 2u && (*plan)[0].id == "pack_a" && (*plan)[1].id == "pack_b"));

    const std::array<sim::ModScriptSet, 2u> two_packs{ReadZipScripts("pack_a", *pack_a),
                                                      ReadZipScripts("pack_b", *pack_b)};
    sim::SimRuntime rt{};
    RegisterLuauRulePipelines(rt.Rules());
    sim::LuauHost luau{rt};
    StableIdRegistry ids{};
    REQUIRE((RunStage1WithRetailSeed(luau, baseline, two_packs, &ids).has_value() &&
             luau.RunStage2Control(two_packs).has_value()));
    const CatalogView view{retail, luau.Prototypes(), &ids};
    const u32 sflare = ids.FindNumericId("ability", "pack_a:solar_flare").value();
    const u32 sblade = ids.FindNumericId("equipment", "pack_a:solar_blade").value();
    const u32 selixir = ids.FindNumericId("item", "pack_a:sun_elixir").value();
    const u32 mtonic = ids.FindNumericId("item", "pack_b:moon_tonic").value();
    const u32 lbeam = ids.FindNumericId("ability", "pack_b:lunar_beam").value();

    DragonCatalog dr{};
    dr.HydrateFromCatalog(view);
    MasterRoster mr{};
    mr.HydrateFromCatalog(view);
    CHECK((dr.Gene(GeneId::Flame).ap_cost == 8u && mr.Get(MasterId::Bunyan).deltas.power == 6 &&
           GrowthService::QueryStep(view, "ryu", 2).hp == 24));

    EquipmentLoadout lo{};
    REQUIRE(EquipItem(lo, view, bof3::party::EquipSlot::Weapon, 2u, 1u).has_value());
    CHECK((ComputeEquipTotals(view, lo).power == 35 &&
           PreviewEquip(view, lo, bof3::party::EquipSlot::Weapon, sblade, 1u).delta.power == 40));
    REQUIRE(EquipItem(lo, view, bof3::party::EquipSlot::Weapon, sblade, 1u).has_value());
    CHECK(ComputeEquipTotals(view, lo).power == 75);

    ShopController shop{};
    shop.Open(0u, retail, {}, nullptr, &view);
    bof3::party::Inventory inv{.currency = 3000};
    REQUIRE((shop.Listings().size() == 4u && shop.BuyItem(sblade, 1u, retail, inv) &&
             shop.BuyItem(selixir, 1u, retail, inv) && shop.BuyItem(1u, 1u, retail, inv) && inv.currency == 1725));

    // CombatResolver uses live PrototypeDb spells, items, and enemies.
    const auto gob = view.ResolveEnemy(10u);
    REQUIRE((gob.has_value() && gob->hp == 180));
    BattleRoster brost{};
    BattleActor ra{};
    BattleActor fa{};
    ra.combatant = {.slot = 0u, .is_ally = true};
    ra.vitals = {.hp = 50, .ap = 40};
    ra.stats = {.level = 6,
                .max_hp = 400,
                .max_ap = 40,
                .power = 20,
                .defense = 10,
                .agility = 10,
                .intelligence = 20,
                .accuracy = 100.0};
    fa.combatant = {.slot = 0u, .enemy_id = 10u, .is_ally = false};
    fa.vitals = {.hp = gob->hp};
    fa.stats = {
        .level = 3, .max_hp = gob->hp, .power = gob->pwr, .defense = gob->def, .agility = gob->agl, .intelligence = 5};
    const auto rb = brost.CreateActor(ra);
    const auto fb = brost.CreateActor(fa);
    const std::array<bof3::BattlerId, 1u> al{rb};
    const std::array<bof3::BattlerId, 1u> en{fb};
    sim::DeterministicRng rng{12345u};
    CombatResolver res{};
    res.SetCatalog(&view);
    CombatOptions opts{.vanilla_caps = false, .catalog = &view};
    const auto fl_out =
        res.ResolveAction(brost, &retail, rb, {.kind = bof3::ActionKind::Ability, .action_id = 1u, .target = fb}, al,
                          en, FormationId::Normal, 0u, false, opts, rng, &inv);
    const auto sf_out =
        res.ResolveAction(brost, &retail, rb, {.kind = bof3::ActionKind::Ability, .action_id = sflare, .target = fb},
                          al, en, FormationId::Normal, 0u, false, opts, rng, &inv);
    CHECK((fl_out.hit && sf_out.hit && brost.Find(rb)->vitals.ap == 29 && sf_out.total_amount > fl_out.total_amount));
    CHECK(res.ResolveAction(brost, &retail, rb, {.kind = bof3::ActionKind::Item, .action_id = 1u, .target = rb}, al, en,
                            FormationId::Normal, 0u, false, opts, rng, &inv)
              .item_consumed);
    CHECK(brost.Find(rb)->vitals.hp == 170);
    CHECK(res.ResolveAction(brost, &retail, rb, {.kind = bof3::ActionKind::Item, .action_id = selixir, .target = rb},
                            al, en, FormationId::Normal, 0u, false, opts, rng, &inv)
              .item_consumed);
    CHECK(brost.Find(rb)->vitals.hp == 400);

    // Failed control reload rolls back; removing pack_b preserves pack_a IDs & loads both old and modded saves.
    const u64 g0 = luau.ReloadGeneration("pack_b");
    CHECK_FALSE(luau.ReloadMod("pack_b", R"(saves.set("pack_b_loaded","bad") error("boom"))").has_value());
    CHECK((luau.ReloadGeneration("pack_b") == g0 &&
           EvaluateLuauRule(&rt.Rules(), "battle.enemy_stat"_id, 100.0).value == doctest::Approx(110.0)));

    SaveGame mod_save = pre_save;
    mod_save.party[0].equip_slots[0] = sblade;
    mod_save.party[0].learned_abilities = {1u, sflare, lbeam};
    mod_save.inventory.stacks.push_back({.item_id = mtonic, .category = 0u, .quantity = 2});
    const auto mod_bytes = SerializeSaveGame(mod_save);

    const std::array<sim::ModScriptSet, 1u> only_a{ReadZipScripts("pack_a", *pack_a)};
    sim::SimRuntime rt2{};
    RegisterLuauRulePipelines(rt2.Rules());
    sim::LuauHost luau2{rt2};
    StableIdRegistry ids2{};
    REQUIRE((RunStage1WithRetailSeed(luau2, baseline, only_a, &ids2).has_value() &&
             luau2.RunStage2Control(only_a).has_value()));
    CHECK((ids2.FindNumericId("ability", "pack_a:solar_flare") == sflare &&
           ids2.FindNumericId("equipment", "pack_a:solar_blade") == sblade &&
           !ids2.FindNumericId("item", "pack_b:moon_tonic").has_value()));
    const CatalogView view2{retail, luau2.Prototypes(), &ids2};
    CHECK((view2.ResolveAbility(1u)->power == 60u && view2.ResolveItem(sblade)->pwr == 50 &&
           !view2.ResolveItem(mtonic).has_value()));

    for (const auto& [bytes, exp_pwr] : {std::pair{&pre_bytes, 35}, std::pair{&mod_bytes, 50}}) {
        PartyRoster pr2{};
        bof3::party::Inventory pi2{};
        const auto dec = DeserializeSaveGame(*bytes);
        REQUIRE(dec.has_value());
        RestorePartyRoster(*dec, pr2, pi2);
        RestoreInventory(*dec, pi2);
        const Character* ch = pr2.Find(pr2.active_members[0]);
        CHECK((ch && ch->progression.level == 6 && ch->progression.HasAbility(1u) && pi2.currency == 2000 &&
               ComputeEquipTotals(view2, ch->equipment).power == exp_pwr));
    }
}

TEST_CASE("Factorio-grade live mid-session modding: add/patch/remove/restore with automatic BOF3 catalog re-sync") {
    using namespace bof3::menu;
    using namespace bof3::party;

    bof3::GameContent retail{};
    retail.abilities.push_back(bof3::Ability{.name = "Flare",
                                             .id = 1u,
                                             .cost = 4u,
                                             .power = 24u,
                                             .elements = 1u,
                                             .type = 0u,
                                             .flags = 0u,
                                             .ability_flags = 0u});
    retail.items = {
        bof3::Item{.name = "Herb",
                   .id = 1u,
                   .category = 0u,
                   .price = 10,
                   .pwr = 0,
                   .def = 0,
                   .agl = 0,
                   .effect = 1u,
                   .magnitude = 50u},
        bof3::Item{.name = "Iron Sword",
                   .id = 2u,
                   .category = 1u,
                   .price = 120,
                   .pwr = 14,
                   .def = 0,
                   .agl = 0,
                   .slot = static_cast<u32>(bof3::party::EquipSlot::Weapon),
                   .eligible = 1u},
    };
    retail.stores.push_back({.slots = {{0u, 1u}, {1u, 2u}}});
    retail.enemy_catalog.push_back(bof3::Enemy{.name = "Goblin",
                                               .id = 10u,
                                               .hp = 45,
                                               .pwr = 10,
                                               .def = 4,
                                               .agl = 7,
                                               .xp = 12,
                                               .money = 20,
                                               .level = 3u,
                                               .drop = {.id = 1u, .category = 0u, .rate = 16u}});
    sim::PrototypeRecord enc{};
    enc.category = "encounter";
    enc.id = "enc_1";
    enc.numbers = {{"formation", 0.0}, {"enemy_0", 10.0}};
    retail.Catalog().Upsert(std::move(enc));

    sim::PrototypeDb baseline{};
    StableIdRegistry ids{};
    SeedRetailPrototypes(&retail, baseline, &ids);

    sim::SimRuntime rt{};
    RegisterLuauRulePipelines(rt.Rules());
    sim::LuauHost luau{rt};

    // Mirrors SceneHost::SyncLivePrototypesFromLuau re-hydrating all live BOF3 subsystems automatically.
    sim::PrototypeDb live_db{};
    CatalogView view{};
    DragonCatalog dragons{};
    MasterRoster masters{};
    ShopController shop{};
    u32 resync_count = 0u;
    auto resync_subsystems = [&](const sim::PrototypeDb& db) {
        live_db = db;
        ids.RegisterFromCatalog(live_db);
        view = CatalogView{retail, live_db, &ids};
        dragons = DragonCatalog{};
        dragons.HydrateFromCatalog(view);
        masters = MasterRoster{};
        masters.HydrateFromCatalog(view);
        if (shop.IsOpen()) {
            shop.SetCatalog(&view);
            shop.SetTab(shop.ActiveTab(), retail);
        }
        ++resync_count;
    };
    luau.SetPrototypesChangedHook([&](const sim::PrototypeDb& db, u64) { resync_subsystems(db); });

    sim::ModScriptSet live_pack{};
    live_pack.mod_id = "live_balance";
    live_pack.control_luau = R"luau(
        commands.add_command("live_buff", "Live mid-session rebalance", function()
            data.mutate(function()
                assert(data.patch("item", "item_1", { price = 33, magnitude = 180 }))
                assert(data.patch("ability", "ability_1", { power = 88, ap_cost = 2 }))
                assert(data.patch("enemy", "enemy_10", { hp = 240, pwr = 29, drop_item = 2, drop_rate = 64 }))
                assert(data.patch("master", "bunyan", { pwr_mod = 5 }))
                assert(data.patch("dragon_gene", "flame", { ap_cost = 5 }))
                assert(data.patch("encounter", "enc_1", { formation = 2 }))
                data.extend({
                    { type = "item", id = "live_balance:dragon_tear", name = "Dragon Tear", category = 0, price = 450, magnitude = 500 },
                    { type = "ability", id = "live_balance:nova", name = "Nova", ap_cost = 7, power = 140, elements = 1 },
                    { type = "enemy", id = "live_balance:gold_slime", name = "Gold Slime", hp = 320, pwr = 35, def = 15, agl = 18, level = 9 },
                })
                assert(data.patch("shop", "shop_0", { stock_count = 3, category_0 = 0, item_0 = 1, category_1 = 1, item_1 = 2, category_2 = 0, item_2 = "live_balance:dragon_tear" }))
            end)
            return "buffed"
        end)
        commands.add_command("live_remove", "Remove live item via data.raw nil", function()
            data.unfreeze()
            data.raw.item["live_balance:dragon_tear"] = nil
            data.refreeze()
            return "removed"
        end)
        commands.add_command("live_restore", "Restore all prototypes to retail baseline", function()
            data.mutate(function()
                assert(data.restore() == true)
            end)
            return "restored"
        end)
    )luau";

    const std::array<sim::ModScriptSet, 1u> mods{live_pack};
    REQUIRE(
        (RunStage1WithRetailSeed(luau, baseline, mods, &ids).has_value() && luau.RunStage2Control(mods).has_value()));
    resync_subsystems(luau.Prototypes());
    shop.Open(0u, retail, {}, nullptr, &view);
    CHECK((resync_count == 1u && view.ResolveItem(1u)->price == 10 && view.ResolveAbility(1u)->power == 24u &&
           view.ResolveEnemy(10u)->hp == 45 && view.ResolveEnemy(10u)->drop.rate == 16u &&
           shop.Listings().size() == 2u));

    // 1. Live mid-session command patches items, abilities, enemies+drops, masters, dragon genes, formations & shops.
    REQUIRE(luau.ExecuteCommand("live_buff").value_or("") == "buffed");
    const u32 tear_id = ids.FindNumericId("item", "live_balance:dragon_tear").value();
    const u32 nova_id = ids.FindNumericId("ability", "live_balance:nova").value();
    const u32 slime_id = ids.FindNumericId("enemy", "live_balance:gold_slime").value();
    CHECK((resync_count == 2u && view.ResolveItem(1u)->price == 33 && view.ResolveItem(1u)->magnitude == 180u &&
           view.ResolveAbility(1u)->power == 88u && view.ResolveAbility(1u)->cost == 2u &&
           view.ResolveEnemy(10u)->hp == 240 && view.ResolveEnemy(10u)->drop.id == 2u &&
           view.ResolveEnemy(10u)->drop.rate == 64u && masters.Get(MasterId::Bunyan).deltas.power == 5 &&
           dragons.Gene(GeneId::Flame).ap_cost == 5u &&
           CatalogView::ReadI64(*view.FindRecord("encounter", "enc_1"), "formation") == 2 &&
           view.ResolveItem(tear_id)->price == 450 && view.ResolveAbility(nova_id)->power == 140u &&
           view.ResolveEnemy(slime_id)->hp == 320 && shop.Listings().size() == 3u &&
           shop.Listings()[0].unit_price == 33));

    // 2. Live data.raw[cat][id] = nil removes the custom item and re-syncs cleanly.
    REQUIRE(luau.ExecuteCommand("live_remove").value_or("") == "removed");
    CHECK((resync_count == 3u && !view.ResolveItem(tear_id).has_value() &&
           luau.Prototypes().find("item", "live_balance:dragon_tear") == nullptr));

    // 3. Live data.restore() restores every modified retail row & shop stock back to exact baseline without restart.
    REQUIRE(luau.ExecuteCommand("live_restore").value_or("") == "restored");
    CHECK((resync_count == 4u && view.ResolveItem(1u)->price == 10 && view.ResolveItem(1u)->magnitude == 50u &&
           view.ResolveAbility(1u)->power == 24u && view.ResolveEnemy(10u)->hp == 45 &&
           view.ResolveEnemy(10u)->drop.rate == 16u &&
           CatalogView::ReadI64(*view.FindRecord("encounter", "enc_1"), "formation") == 0 &&
           !view.ResolveAbility(nova_id).has_value() && !view.ResolveEnemy(slime_id).has_value() &&
           shop.Listings().size() == 2u && shop.Listings()[0].unit_price == 10));
}

} // namespace
