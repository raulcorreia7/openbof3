#include <bof3/systems/area_registry.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/systems/stats.hpp>
#include <engine/base/containers/dynamic_bitset.hpp>
#include <engine/base/sha256.hpp>
#include <engine/sim/save_schema.hpp>

#include <cstring>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace bof3::systems;
using core::operator""_id;

struct HeroSeed {
    i64 hp = 0;
    i64 pwr = 0;
    i64 intl = 0;
};
constexpr HeroSeed kRyuSeed{180, 26, 16};
constexpr HeroSeed kReiSeed{210, 30, 16};
constexpr HeroSeed kNinaSeed{165, 26, 34};
constexpr i64 kInitialZenny = 500;
constexpr i64 kCampRewardZenny = 320;
constexpr i64 kShopSpendZenny = 200;
constexpr i64 kHerbPickupQty = 6;
constexpr i64 kHerbUsedQty = 2;
constexpr i64 kTearPickupQty = 3;
constexpr i64 kRyuStartLevel = 4;
constexpr i64 kRyuStartAp = 40;
constexpr i64 kRyuStartDef = 18;
constexpr i64 kRyuStartAgi = 22;
constexpr f64 kBroadSwordPowerBonus = 18.0;
constexpr f64 kDragonBladePowerBonus = 46.0;
constexpr f64 kFlameGenePctBonus = 40.0;
constexpr f64 kForceGeneFlatBonus = 15.0;
constexpr f64 kMasterPowerPerLvl = 4.0;
constexpr i64 kMasterLessonLvl = 2;
constexpr i64 kMidGameLevelBonus = 10;
constexpr usize kFlagClearedWoods = 1u;
constexpr usize kFlagUnlockedDauna = 2u;
constexpr usize kFlagClearedManor = 3u;
constexpr usize kFlagCrossedDesert = 4u;
constexpr usize kFlagEnteredMyria = 5u;
constexpr usize kStoryFlagCount = 16u;
constexpr u32 kWorldStateTypeTag = 0x574F524Cu;
constexpr u64 kSaveCreatedAtSec = 1766400000u;
constexpr u64 kSavePlayDurationSec = 14820u;
constexpr usize kTamperByteOffset = 20u;
constexpr byte kTamperXorMask = static_cast<byte>(0x01u);

struct WorldProgress {
    core::DynamicBitSet story_flags;
    AreaId current_area{};
    usize area_visits = 0u;
    usize chapter_starts = 0u;
};

entt::entity SpawnHero(entt::registry& reg, HeroSeed seed) {
    const entt::entity e = reg.create();
    const BaseAttributes base{kRyuStartLevel, seed.hp, kRyuStartAp, seed.pwr, kRyuStartDef, kRyuStartAgi, seed.intl};
    reg.emplace<BaseAttributes>(e, base);
    reg.emplace<Vitals>(e, Vitals{seed.hp, kRyuStartAp, 0.0, kDefaultAtbThreshold});
    return e;
}

void RegisterBof3World(DomainRegistry& catalog, WorldProgress& progress) {
    const WorldId world_id{"world.bof3"};
    for (const AreaEntry& area : {
             AreaEntry{AreaId{"area.001"}, world_id, "cedar_woods", "Cedar Woods", "cedar.luau", "bgm_woods"_id, false},
             AreaEntry{AreaId{"area.004"}, world_id, "childhood_camp", "Childhood Camp", "camp.luau", "bgm_camp"_id,
                       true},
             AreaEntry{AreaId{"area.024"}, world_id, "dauna_mines", "Dauna Mines", "dauna.luau", "bgm_mines"_id, false},
             AreaEntry{AreaId{"area.031"}, world_id, "mcneil_manor", "McNeil Manor", "manor.luau", "bgm_manor"_id,
                       false},
             AreaEntry{AreaId{"area.042"}, world_id, "wyndia", "Wyndia", "wyndia.luau", "bgm_wyndia"_id, true},
             AreaEntry{AreaId{"area.072"}, world_id, "desert_of_death", "Desert of Death", "desert.luau",
                       "bgm_desert"_id, false},
             AreaEntry{AreaId{"area.096"}, world_id, "myria_station", "Myria Station", "myria.luau", "bgm_myria"_id,
                       false},
         }) {
        catalog.RegisterArea(area);
        catalog.BindAreaHook(area.id, [&progress](entt::registry&, AreaId entered) {
            progress.current_area = entered;
            ++progress.area_visits;
        });
    }
    for (const ChapterEntry& ch : {
             ChapterEntry{ChapterId{"ch.01"}, "childhood", "Childhood", "ch1.luau", AreaId{"area.001"}},
             ChapterEntry{ChapterId{"ch.02"}, "adulthood", "Adulthood", "ch2.luau", AreaId{"area.024"}},
             ChapterEntry{ChapterId{"ch.03"}, "endgame", "Myria Station", "ch3.luau", AreaId{"area.072"}},
         }) {
        catalog.RegisterChapter(ch);
        catalog.BindChapterHook(ch.id, [&progress](entt::registry&, ChapterId) { ++progress.chapter_starts; });
    }
}

std::vector<byte> SerializeWorldBlob(const WorldProgress& progress, const Inventory& inv, i64 ryu_power,
                                     usize active_count) {
    u64 flag_bits = 0u;
    for (usize bit = 0u; bit < kStoryFlagCount; ++bit) {
        if (progress.story_flags.Test(bit)) flag_bits |= (1ULL << bit);
    }
    const u64 words[] = {progress.current_area.value.hash,
                         static_cast<u64>(progress.area_visits),
                         static_cast<u64>(progress.chapter_starts),
                         static_cast<u64>(inv.currency),
                         static_cast<u64>(StackCount(inv, "healing_herb"_id)),
                         static_cast<u64>(ryu_power),
                         static_cast<u64>(active_count),
                         flag_bits};
    std::vector<byte> out(sizeof(words));
    std::memcpy(out.data(), words, sizeof(words));
    return out;
}

void RunChildhoodChapter(entt::registry& reg, const DomainRegistry& catalog, WorldProgress& progress,
                         PartyRoster& roster, Inventory& inv) {
    CHECK(catalog.DispatchChapterStart(reg, ChapterId{"ch.01"}) == 1u);
    CHECK(catalog.DispatchAreaEnter(reg, AreaId{"area.001"}) == 1u);
    CHECK(AddStack(inv, "healing_herb"_id, kHerbPickupQty) == kHerbPickupQty);
    CHECK(RemoveStack(inv, "healing_herb"_id, kHerbUsedQty));
    progress.story_flags.Set(kFlagClearedWoods, true);

    CHECK(catalog.DispatchAreaEnter(reg, AreaId{"area.004"}) == 1u);
    inv.currency += kCampRewardZenny;
    inv.currency -= kShopSpendZenny;
    CHECK(AddStack(inv, "ammonia"_id, kTearPickupQty) == kTearPickupQty);
    REQUIRE(roster.ActiveCount() == 2u);
}

void RunAdulthoodChapter(entt::registry& reg, const DomainRegistry& catalog, WorldProgress& progress,
                         PartyRoster& roster, Inventory& inv, entt::entity ryu, entt::entity nina) {
    CHECK(catalog.DispatchChapterStart(reg, ChapterId{"ch.02"}) == 1u);
    CHECK(catalog.DispatchAreaEnter(reg, AreaId{"area.024"}) == 1u);
    progress.story_flags.Set(kFlagUnlockedDauna, true);

    reg.patch<BaseAttributes>(ryu, [](BaseAttributes& b) { b.level += kMidGameLevelBonus; });
    CHECK(AddPartyMember(roster, nina, true));
    CHECK(catalog.DispatchAreaEnter(reg, AreaId{"area.031"}) == 1u);
    progress.story_flags.Set(kFlagClearedManor, true);

    CHECK(catalog.DispatchAreaEnter(reg, AreaId{"area.042"}) == 1u);
    const UniqueItem broad_spec{
        "wpn_broad_sword"_id,
        "Broad Sword",
        kDefaultItemLevel,
        {},
        {StatModifier{{}, entt::null, StatKind::Power, ModifierOp::Flat, kBroadSwordPowerBonus}},
    };
    const entt::entity broad = CreateUniqueItem(reg, inv, broad_spec);
    REQUIRE(EquipUniqueItem(reg, ryu, inv, "slot_weapon"_id, broad));
    CHECK(ResolveDirtyStats(reg) >= 1u);
    CHECK(reg.get<ResolvedAttributes>(ryu).power == kRyuSeed.pwr + static_cast<i64>(kBroadSwordPowerBonus));

    const UniqueItem dragon_spec{
        "wpn_dragon_blade"_id,
        "Dragon Blade",
        kMidGameLevelBonus,
        {"affix_Wyrmfire"_id},
        {StatModifier{{}, entt::null, StatKind::Power, ModifierOp::Flat, kDragonBladePowerBonus}},
    };
    const entt::entity dragon_blade = CreateUniqueItem(reg, inv, dragon_spec);
    REQUIRE(EquipUniqueItem(reg, ryu, inv, "slot_weapon"_id, dragon_blade));
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(ryu).power == kRyuSeed.pwr + static_cast<i64>(kDragonBladePowerBonus));
    CHECK(UnequipSlot(reg, ryu, inv, "slot_weapon"_id).has_value());
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(ryu).power == kRyuSeed.pwr);
}

void RunEndgameGenesAndMaster(entt::registry& reg, const DomainRegistry& catalog, WorldProgress& progress,
                              entt::entity ryu) {
    CHECK(catalog.DispatchChapterStart(reg, ChapterId{"ch.03"}) == 1u);
    CHECK(catalog.DispatchAreaEnter(reg, AreaId{"area.072"}) == 1u);
    progress.story_flags.Set(kFlagCrossedDesert, true);
    CHECK(catalog.DispatchAreaEnter(reg, AreaId{"area.096"}) == 1u);
    progress.story_flags.Set(kFlagEnteredMyria, true);

    StringMap<GeneEntry> gene_catalog;
    GeneEntry flame{"gene_flame"_id, "Flame", {}, true};
    flame.modifiers.push_back(
        StatModifier{{}, entt::null, StatKind::Power, ModifierOp::PercentAdd, kFlameGenePctBonus});
    gene_catalog.emplace("flame", std::move(flame));
    GeneEntry force{"gene_force"_id, "Force", {}, true};
    force.modifiers.push_back(StatModifier{{}, entt::null, StatKind::Power, ModifierOp::Flat, kForceGeneFlatBonus});
    gene_catalog.emplace("force", std::move(force));
    REQUIRE(UnlockGene(reg, ryu, "gene_flame"_id));
    REQUIRE(UnlockGene(reg, ryu, "gene_force"_id));
    const core::StrID spliced_pair[2] = {"gene_flame"_id, "gene_force"_id};
    REQUIRE(SpliceGenes(reg, ryu, spliced_pair, gene_catalog, "form_warrior_dragon"_id));
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<DragonGenes>(ryu).transformed);
    CHECK(reg.get<ResolvedAttributes>(ryu).power > kRyuSeed.pwr);
    RevertDragonForm(reg, ryu);
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(ryu).power == kRyuSeed.pwr);

    MasterSpec bunyan{"master_bunyan"_id, "Bunyan", {}, {MasterLesson{kMasterLessonLvl, "skill_super_combo"_id}}};
    bunyan.level_up_bonuses.push_back(
        StatModifier{{}, entt::null, StatKind::Power, ModifierOp::Flat, kMasterPowerPerLvl});
    EnrollMaster(reg, ryu, bunyan.master_id);
    CHECK(AdvanceMasterLevel(reg, ryu, bunyan).empty());
    const auto learned = AdvanceMasterLevel(reg, ryu, bunyan);
    REQUIRE(learned.size() == 1u);
    CHECK(learned[0] == "skill_super_combo"_id);
    CHECK(ResolveDirtyStats(reg) == 1u);
    CHECK(reg.get<ResolvedAttributes>(ryu).power ==
          kRyuSeed.pwr + static_cast<i64>(kMasterPowerPerLvl * kMasterLessonLvl));
}

} // namespace

TEST_CASE("scenario world_locations: multi-chapter progression and SaveEnvelope v2 round-trip") {
    entt::registry reg;
    RegisterStatReactors(reg);

    DomainRegistry catalog;
    WorldProgress progress{};
    progress.story_flags.resize(kStoryFlagCount, false);
    RegisterBof3World(catalog, progress);

    const entt::entity ryu = SpawnHero(reg, kRyuSeed);
    const entt::entity rei = SpawnHero(reg, kReiSeed);
    const entt::entity nina = SpawnHero(reg, kNinaSeed);

    PartyRoster roster;
    REQUIRE(AddPartyMember(roster, ryu, true));
    REQUIRE(AddPartyMember(roster, rei, true));
    CHECK(ResolveDirtyStats(reg) == 3u);

    Inventory inv{};
    inv.currency = kInitialZenny;

    RunChildhoodChapter(reg, catalog, progress, roster, inv);
    RunAdulthoodChapter(reg, catalog, progress, roster, inv, ryu, nina);
    RunEndgameGenesAndMaster(reg, catalog, progress, ryu);

    CHECK(progress.chapter_starts == 3u);
    CHECK(progress.area_visits == 7u);
    CHECK(progress.current_area == AreaId{"area.096"});
    CHECK(progress.story_flags.Test(kFlagClearedWoods));
    CHECK(progress.story_flags.Test(kFlagUnlockedDauna));
    CHECK(progress.story_flags.Test(kFlagClearedManor));
    CHECK(progress.story_flags.Test(kFlagCrossedDesert));
    CHECK(progress.story_flags.Test(kFlagEnteredMyria));
    CHECK(inv.currency == kInitialZenny + kCampRewardZenny - kShopSpendZenny);
    CHECK(StackCount(inv, "healing_herb"_id) == kHerbPickupQty - kHerbUsedQty);

    sim::SaveEnvelope env{};
    env.created_at = kSaveCreatedAtSec;
    env.play_seconds = kSavePlayDurationSec;
    env.mods.push_back({"bof3.base", "1.0.0", core::Sha256Hex("base")});
    REQUIRE(env.UpsertRecord({
        "world.progress",
        kWorldStateTypeTag,
        SerializeWorldBlob(progress, inv, reg.get<ResolvedAttributes>(ryu).power, roster.ActiveCount()),
    }));

    const auto encoded = sim::EncodeSaveV2(env);
    REQUIRE(encoded.has_value());
    const Str digest_a = core::Sha256Hex(*encoded);

    const auto decoded = sim::DecodeSaveV2(*encoded);
    REQUIRE(decoded.has_value());
    const auto* rec = decoded->FindRecord("world.progress");
    REQUIRE(rec != nullptr);
    CHECK(rec->payload == env.records[0].payload);
    CHECK(decoded->play_seconds == kSavePlayDurationSec);

    const auto reencoded = sim::EncodeSaveV2(*decoded);
    REQUIRE(reencoded.has_value());
    CHECK(core::Sha256Hex(*reencoded) == digest_a);

    auto tampered = *encoded;
    tampered[kTamperByteOffset] =
        static_cast<byte>(static_cast<u8>(tampered[kTamperByteOffset]) ^ static_cast<u8>(kTamperXorMask));
    CHECK(sim::DecodeSaveV2(tampered).error() == sim::SaveSchemaError::ChecksumMismatch);

    const sim::SaveModRef active_mods[2] = {
        {"bof3.base", "1.0.0", core::Sha256Hex("base")},
        {"bof3.hd_audio", "1.0.0", core::Sha256Hex("audio")},
    };
    const auto diff = decoded->Diff(active_mods);
    CHECK(diff.Compatible());
    CHECK(diff.added.size() == 1u);
}
