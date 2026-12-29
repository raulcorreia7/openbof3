// [bof3:boss.registry] Boss encounter catalog (all 35 overlays BOSS001..BOSS055) and PrototypeDb hydration.
// Source: bof3-decomp src/overlays/boss/boss001/13/ .. boss055/16/
#include <bof3/story/encounters/bosses.hpp>
#include <engine/core/checked.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <initializer_list>
#include <utility>

namespace bof3::story::boss {
namespace {

using bof3::core::CatalogView;
using bof3::core::StableIdRegistry;

constexpr u16 kRecCharred = kGaryMogu.charred_scene_record;
constexpr u16 kRecArena = 0x83u;
constexpr u16 kRecBalio = 0xEEu;
constexpr u16 kRecSunder = 0xEFu;
constexpr u16 kRecContestGarr = 0xAAu;
constexpr u16 kRecGarrArena = 0x15Cu;
constexpr u16 kRecMikba = kMikbaWeretiger.human_form_scene_record;
constexpr u16 kRecDragonLord = 467u;
constexpr u16 kRecMyriaLower = 0x30Du;
constexpr u16 kRecMyriaUpper = 0x30Cu;

enum class BossTrait : u8 {
    None = 0u,
    RetreatHp = 1u << 0u,
    WeretigerHook = 1u << 1u,
    FloorCharring = 1u << 2u,
    SpinDefeat = 1u << 3u,
    OverlayPrims = 1u << 4u,
};

constexpr BossTrait operator|(BossTrait a, BossTrait b) noexcept {
    return static_cast<BossTrait>(std::to_underlying(a) | std::to_underlying(b));
}

constexpr bool HasTrait(BossTrait mask, BossTrait bit) noexcept {
    return (std::to_underlying(mask) & std::to_underlying(bit)) != 0u;
}

struct BossPartSpec {
    StrView name{};
    u16 scene_record = 0u;
    u8 script_id = 0u;
    bool targetable = true;
    bool overlay_layer = false;
};

struct BossSpec {
    u32 boss_id = 0u;
    StrView name{};
    StrView display_name{};
    u8 part_count = 1u;
    std::array<BossPartSpec, kMaxBossParts> parts{};
    BossTrait traits = BossTrait::None;
    u16 restore_scene_record = 0u;
    decltype(BossEncounter::on_init) on_init = InitBoss;
    decltype(BossEncounter::on_event) on_event = OnBossEvent;
    decltype(BossEncounter::on_tick) on_tick = TickBoss;
    decltype(BossEncounter::on_ending) on_ending = DecideBossEnding;
};

constexpr BossPartSpec Part(StrView name, u16 scene_record = 0u, u8 script_id = 0u) noexcept {
    return {.name = name, .scene_record = scene_record, .script_id = script_id, .targetable = true};
}
constexpr BossPartSpec OverlayPart(StrView name, u8 script_id = 1u) noexcept {
    return {.name = name, .script_id = script_id, .targetable = false, .overlay_layer = true};
}
constexpr BossPartSpec LayerPart(StrView name, u8 script_id = 0u, u16 scene_record = 0u) noexcept {
    return {.name = name, .scene_record = scene_record, .script_id = script_id, .targetable = false};
}

constexpr BossSpec MakeBoss(u32 id, StrView name, StrView display_name, std::initializer_list<BossPartSpec> part_list,
                            BossTrait traits, u16 restore_rec, decltype(BossEncounter::on_init) on_init,
                            decltype(BossEncounter::on_event) on_event, decltype(BossEncounter::on_tick) on_tick,
                            decltype(BossEncounter::on_ending) on_ending) noexcept {
    BossSpec spec{.boss_id = id,
                  .name = name,
                  .display_name = display_name,
                  .part_count = static_cast<u8>(part_list.size()),
                  .traits = traits,
                  .restore_scene_record = restore_rec,
                  .on_init = on_init,
                  .on_event = on_event,
                  .on_tick = on_tick,
                  .on_ending = on_ending};
    usize i = 0u;
    for (const BossPartSpec& p : part_list) {
        if (i < kMaxBossParts) spec.parts[i++] = p;
    }
    return spec;
}

using T = BossTrait;

// Complete 35-entry boss encounter catalog (BOSS001..BOSS055) with 1:1 bespoke state machines.
constexpr std::array<BossSpec, kBossCount> kAllBossSpecs{{
    MakeBoss(1u, "boss001", "Gary & Mogu", {Part("Gary", kRecCharred, 1u), Part("Mogu", kRecCharred, 0u)},
             T::FloorCharring, kRecCharred, InitGaryMogu, OnGaryMoguEvent, TickGaryMogu, DecideGaryMoguEnding),
    MakeBoss(2u, "boss002", "Nue", {Part("Nue Body", 0u, 0u), Part("Nue Claws", 0u, 1u)}, T::RetreatHp, 0u, InitBoss,
             OnNueEvent, TickNueRetreat, DecideNueEnding),
    MakeBoss(4u, "boss004", "Mine Crew", {Part("Miner", kRecCharred, 1u), Part("Foreman", kRecCharred, 1u)},
             T::FloorCharring, kRecCharred, InitMineCrew, OnMineCrewEvent, TickMineCrew, DecideMineCrewEnding),
    MakeBoss(7u, "boss007", "Operator", {Part("Worker", 0u, 0u), Part("Operator", 0u, 1u)}, T::None, 0u, InitOperator,
             OnOperatorEvent, TickOperator, DecideOperatorEnding),
    MakeBoss(8u, "boss008", "Arena Challengers", {Part("Challenger", kRecArena, 0u)}, T::OverlayPrims, kRecArena,
             InitBoss, OnArenaChallengerEvent, TickArenaChallenger, DecideArenaChallengerEnding),
    MakeBoss(12u, "boss012", "Amalgam", {Part("Amalgam Core"), OverlayPart("Amalgam Aura", 1u)}, T::OverlayPrims, 0u,
             InitAmalgam, OnAmalgamEvent, TickAmalgam, DecideAmalgamEnding),
    MakeBoss(13u, "boss013", "Balio & Sunder",
             {Part("Balio", kRecBalio, 0u), Part("Sunder", kRecSunder, 1u), LayerPart("Nina Captive", 5u)}, T::None,
             kRecBalio, InitBalioSunder, OnBalioSunderEvent, TickBalioSunder, DecideBalioSunderEnding),
    MakeBoss(14u, "boss014", "Rocky", {Part("Rocky")}, T::None, 0u, InitBoss, OnRockyEvent, TickRocky,
             DecideRockyEnding),
    MakeBoss(15u, "boss015", "Pooch", {Part("Pooch")}, T::None, 0u, InitBoss, OnPoochEvent, TickPooch,
             DecidePoochEnding),
    MakeBoss(17u, "boss017", "Mutant", {Part("Mutant Core"), Part("Mutant Left"), Part("Mutant Right")}, T::None, 0u,
             InitBoss, OnMutantEvent, TickMutant, DecideMutantEnding),
    MakeBoss(18u, "boss018", "Cawer & Claw", {Part("Contestant"), Part("Right Dodai"), Part("Left Dodai")}, T::None, 0u,
             InitContestDodai, OnContestDodaiEvent, TickContestDodai, DecideContestDodaiEnding),
    MakeBoss(21u, "boss021", "Emitai", {Part("Emitai"), Part("Golem")}, T::None, 0u, InitBoss, OnContestEmitaiEvent,
             TickContestEmitai, DecideContestEmitaiEnding),
    MakeBoss(22u, "boss022", "Contest Garr", {Part("Garr", kRecContestGarr, 6u)}, T::None, kRecContestGarr,
             InitContestGarr, OnContestGarrEvent, TickContestGarr, DecideContestGarrEnding),
    MakeBoss(23u, "boss023", "Bully", {Part("Bully Leader"), Part("Bully Left"), Part("Bully Right")}, T::None, 0u,
             InitBullyTrio, OnBullyTrioEvent, TickBullyTrio, DecideBullyTrioEnding),
    MakeBoss(24u, "boss024", "Stallion", {Part("Stallion Torso"), Part("Balio Head"), Part("Sunder Head")}, T::None, 0u,
             InitBoss, OnStallionEvent, TickStallion, DecideStallionEnding),
    MakeBoss(25u, "boss025", "Zig Duel", {Part("Beyd"), Part("Zig")}, T::None, 0u, InitBeydZigDuel, OnBeydZigDuelEvent,
             TickBeydZigDuel, DecideBeydZigDuelEnding),
    MakeBoss(28u, "boss028", "Garr Arena", {Part("Garr", kRecGarrArena, 0u), OverlayPart("Drop Shadow", 6u)},
             T::OverlayPrims, kRecGarrArena, InitBoss, OnGarrArenaEvent, TickGarrArena, DecideGarrArenaEnding),
    MakeBoss(29u, "boss029", "Dolphin", {Part("Dolphin")}, T::None, 0u, InitBoss, OnDolphinEvent, TickDolphin,
             DecideDolphinEnding),
    MakeBoss(30u, "boss030", "Gisshan", {Part("Gisshan"), Part("Scylla"), Part("Charybdis")}, T::None, 0u, InitBoss,
             OnGisshanEvent, TickGisshan, DecideGisshanEnding),
    MakeBoss(31u, "boss031", "Garr", {Part("Garr"), OverlayPart("Garr Spear", 1u)}, T::None, 0u, InitBoss,
             OnGarrShrineEvent, TickGarrShrine, DecideGarrContestEnding),
    MakeBoss(32u, "boss032", "Dragon Zombie", {Part("Dragon Zombie")}, T::None, 0u, InitBoss, OnDragonZombieEvent,
             TickDragonZombie, DecideDragonZombieEnding),
    MakeBoss(33u, "boss033", "Guardian", {Part("Guardian Body"), OverlayPart("Dive Overlay", 1u)},
             T::RetreatHp | T::OverlayPrims, 0u, InitBoss, OnGuardianEvent, TickGuardian, DecideGuardianEnding),
    MakeBoss(34u, "boss034", "Mikba", {Part("Mikba Demon", kRecMikba, 0u), OverlayPart("Mikba Aura", 1u)},
             T::WeretigerHook | T::SpinDefeat | T::OverlayPrims, kRecMikba, InitBoss, OnMikbaWeretigerEvent,
             TickMikbaWeretiger, DecideMikbaWeretigerEnding),
    MakeBoss(35u, "boss035", "Gaist", {Part("Gaist"), Part("Gaist Torch"), OverlayPart("Gaist Flame", 1u)},
             T::OverlayPrims, 0u, InitBoss, OnGaistEvent, TickGaist, DecideGaistEnding),
    MakeBoss(36u, "boss036", "Angler", {Part("Angler Body"), Part("Angler Lure"), OverlayPart("Cast Overlay", 1u)},
             T::OverlayPrims, 0u, InitBoss, OnAnglerEvent, TickAngler, DecideAnglerEnding),
    MakeBoss(37u, "boss037", "Elder", {Part("Elder Core"), Part("Elder Left Arm"), Part("Elder Right Arm")}, T::None,
             0u, InitBoss, OnElderEvent, TickElder, DecideElderEnding),
    MakeBoss(38u, "boss038", "Ammonite", {Part("Ammonite Shell"), Part("Ammonite Tentacles")}, T::None, 0u,
             InitAmmonite, OnAmmoniteEvent, TickAmmonite, DecideAmmoniteEnding),
    MakeBoss(40u, "boss040", "Huge Slug", {Part("Huge Slug")}, T::None, 0u, InitBoss, OnHugeSlugEvent, TickHugeSlug,
             DecideHugeSlugEnding),
    MakeBoss(42u, "boss042", "Sample 4", {Part("Sample 4")}, T::None, 0u, InitBoss, OnSampleFourEvent, TickSampleFour,
             DecideSampleFourEnding),
    MakeBoss(49u, "boss049", "Manmo", {Part("Manmo")}, T::None, 0u, InitBoss, OnManmoEvent, TickManmo,
             DecideManmoEnding),
    MakeBoss(50u, "boss050", "Elder Archmage", {Part("Archmage Body"), OverlayPart("Attack Overlay", 1u)},
             T::OverlayPrims, 0u, InitBoss, OnArchmageEvent, TickArchmage, DecideArchmageEnding),
    MakeBoss(51u, "boss051", "Chimera", {Part("Chimera Body"), Part("Chimera Head"), OverlayPart("Strike Overlay", 2u)},
             T::OverlayPrims, 0u, InitBoss, OnChimeraEvent, TickChimera, DecideChimeraEnding),
    MakeBoss(52u, "boss052", "Teepo", {Part("Teepo Body"), Part("Teepo Wings"), OverlayPart("Cast Overlay", 2u)},
             T::OverlayPrims, 0u, InitBoss, OnTeepoEvent, TickTeepo, DecideTeepoEnding),
    MakeBoss(54u, "boss054", "Dragon Lord",
             {Part("Dragon Lord Core", kRecDragonLord, 0u), Part("Dragon Lord Head", kRecDragonLord, 1u),
              OverlayPart("Barrage Overlay", 2u)},
             T::OverlayPrims, kRecDragonLord, InitBoss, OnDragonLordEvent, TickDragonLord, DecideDragonLordEnding),
    MakeBoss(55u, "boss055", "Myria",
             {LayerPart("Myria Lower Layer", 0u, kRecMyriaLower), LayerPart("Myria Upper Layer", 1u, kRecMyriaUpper),
              Part("Myria Core Layer", kRecMyriaUpper, 2u), OverlayPart("Myria Holocaust Overlay", 3u)},
             T::OverlayPrims, 0u, InitMyriaFinal, OnMyriaFinalEvent, TickMyriaFinal, DecideMyriaFinalEnding),
}};

[[nodiscard]] BossEncounter ToBossEncounter(const BossSpec& spec) {
    BossEncounter prog{
        .boss_id = spec.boss_id,
        .name = Str{spec.name},
        .display_name = Str{spec.display_name},
        .part_count = spec.part_count,
        .has_retreat_hp = HasTrait(spec.traits, T::RetreatHp),
        .has_weretiger_hook = HasTrait(spec.traits, T::WeretigerHook),
        .has_floor_charring = HasTrait(spec.traits, T::FloorCharring),
        .has_spin_defeat = HasTrait(spec.traits, T::SpinDefeat),
        .emits_overlay_prims = HasTrait(spec.traits, T::OverlayPrims),
        .restore_scene_record = spec.restore_scene_record,
        .on_init = spec.on_init,
        .on_event = spec.on_event,
        .on_tick = spec.on_tick,
        .on_ending = spec.on_ending,
    };
    for (usize i = 0u; i < kMaxBossParts; ++i) {
        prog.parts[i] = BossPartDesc{.name = Str{spec.parts[i].name},
                                     .scene_record = spec.parts[i].scene_record,
                                     .script_id = spec.parts[i].script_id,
                                     .targetable = spec.parts[i].targetable,
                                     .overlay_layer = spec.parts[i].overlay_layer};
    }
    return prog;
}

void ApplyFlagIfPresent(const sim::PrototypeRecord& rec, const Str& key, bool& field) {
    if (rec.flags.contains(key)) field = CatalogView::ReadBool(rec, key, field);
}

[[nodiscard]] u32 ResolveBossNumericId(const ProgramRegistry<BossEncounter>& registry, const sim::PrototypeRecord& rec,
                                       const StableIdRegistry* ids) noexcept {
    if (const u32 explicit_id = CatalogView::ReadU32(rec, "boss_id", 0u); explicit_id != 0u) return explicit_id;
    if (const u32 idx = CatalogView::ReadU32(rec, "index", 0u); idx != 0u) return idx;
    if (const BossEncounter* by_name = registry.FindByName(rec.id); by_name != nullptr && by_name->boss_id != 0u) {
        return by_name->boss_id;
    }
    if (ids != nullptr) {
        if (const auto mapped = ids->FindNumericId("boss", rec.id); mapped.has_value()) return *mapped;
    }
    return StableIdRegistry::DeterministicCustomId("boss", rec.id);
}

void ApplyBossPrototypeRecord(const sim::PrototypeRecord& rec, BossEncounter& target) {
    const StrView disp = CatalogView::ReadStr(rec, "display_name");
    const StrView fallback_name = CatalogView::ReadStr(rec, "name");
    if (!disp.empty()) {
        target.display_name = Str{disp};
    } else if (!fallback_name.empty()) {
        target.display_name = Str{fallback_name};
    }
    if (rec.numbers.contains("part_count")) {
        target.part_count = static_cast<u8>(std::clamp<u32>(CatalogView::ReadU32(rec, "part_count", target.part_count),
                                                            1u, static_cast<u32>(kMaxBossParts)));
    }
    if (rec.numbers.contains("restore_scene_record")) {
        target.restore_scene_record =
            static_cast<u16>(CatalogView::ReadU32(rec, "restore_scene_record", target.restore_scene_record));
    }
    ApplyFlagIfPresent(rec, "has_retreat_hp", target.has_retreat_hp);
    ApplyFlagIfPresent(rec, "has_weretiger_hook", target.has_weretiger_hook);
    ApplyFlagIfPresent(rec, "has_floor_charring", target.has_floor_charring);
    ApplyFlagIfPresent(rec, "has_spin_defeat", target.has_spin_defeat);
    ApplyFlagIfPresent(rec, "emits_overlay_prims", target.emits_overlay_prims);
    if (const StrView hook = CatalogView::ReadStr(rec, "script_hook"); !hook.empty()) {
        target.script_hook_id = ::core::StrID{hook};
    }
    for (usize i = 0u; i < target.part_count && i < kMaxBossParts; ++i) {
        const Str pfx = std::format("part_{}_", i);
        if (const StrView pname = CatalogView::ReadStr(rec, pfx + "name"); !pname.empty()) {
            target.parts[i].name = Str{pname};
        }
        if (rec.numbers.contains(pfx + "scene_record")) {
            target.parts[i].scene_record =
                static_cast<u16>(CatalogView::ReadU32(rec, pfx + "scene_record", target.parts[i].scene_record));
        }
        if (rec.numbers.contains(pfx + "script_id")) {
            target.parts[i].script_id =
                static_cast<u8>(CatalogView::ReadU32(rec, pfx + "script_id", target.parts[i].script_id));
        }
        ApplyFlagIfPresent(rec, pfx + "targetable", target.parts[i].targetable);
        ApplyFlagIfPresent(rec, pfx + "overlay_layer", target.parts[i].overlay_layer);
    }
}

} // namespace

void RegisterAllBosses(ProgramRegistry<BossEncounter>& registry) {
    for (const BossSpec& spec : kAllBossSpecs) registry.Register(spec.boss_id, spec.name, ToBossEncounter(spec));
}

void SeedBossPrototypes(const ProgramRegistry<BossEncounter>& registry, sim::PrototypeDb& out_db,
                        StableIdRegistry* ids) {
    for (const auto& entry : registry.Entries()) {
        const Str& key = entry.name.empty() ? std::format("boss{:03d}", entry.id) : entry.name;
        if (out_db.find("boss", key) == nullptr) {
            const BossEncounter& prog = entry.program;
            sim::PrototypeRecord rec{};
            rec.category = "boss";
            rec.id = key;
            rec.numbers["boss_id"] = prog.boss_id;
            rec.numbers["index"] = prog.boss_id;
            rec.numbers["part_count"] = prog.part_count;
            rec.numbers["restore_scene_record"] = prog.restore_scene_record;
            rec.strings["name"] = prog.name;
            rec.strings["display_name"] = prog.display_name;
            rec.flags["has_retreat_hp"] = prog.has_retreat_hp;
            rec.flags["has_weretiger_hook"] = prog.has_weretiger_hook;
            rec.flags["has_floor_charring"] = prog.has_floor_charring;
            rec.flags["has_spin_defeat"] = prog.has_spin_defeat;
            rec.flags["emits_overlay_prims"] = prog.emits_overlay_prims;
            for (usize i = 0u; i < prog.part_count && i < kMaxBossParts; ++i) {
                const Str pfx = std::format("part_{}_", i);
                rec.strings[pfx + "name"] = prog.parts[i].name;
                rec.numbers[pfx + "scene_record"] = prog.parts[i].scene_record;
                rec.numbers[pfx + "script_id"] = prog.parts[i].script_id;
                rec.flags[pfx + "targetable"] = prog.parts[i].targetable;
                rec.flags[pfx + "overlay_layer"] = prog.parts[i].overlay_layer;
            }
            out_db.Upsert(std::move(rec), "bof3.retail_baseline");
        }
        if (ids != nullptr) (void)ids->Register("boss", key, entry.id);
    }
}

void HydrateFromCatalog(ProgramRegistry<BossEncounter>& registry, const sim::PrototypeDb& db,
                        const StableIdRegistry* ids) {
    if (registry.Count() == 0u) RegisterAllBosses(registry);

    for (const Str& id : db.Ids("enemy")) {
        const auto* rec = db.find("enemy", id);
        if (rec == nullptr || !CatalogView::ReadBool(*rec, "boss", false)) continue;
        const u32 boss_id = CatalogView::ReadU32(*rec, "boss_id", CatalogView::ReadU32(*rec, "special_id", 0u));
        if (boss_id == 0u) continue;
        if (BossEncounter* existing = registry.FindMutable(boss_id)) {
            if (const StrView name = CatalogView::ReadStr(*rec, "name"); !name.empty()) {
                existing->display_name = Str{name};
            }
        }
    }

    for (const Str& id : db.Ids("boss")) {
        const auto* rec = db.find("boss", id);
        if (rec == nullptr) continue;
        const u32 boss_id = ResolveBossNumericId(registry, *rec, ids);
        if (BossEncounter* existing = registry.FindMutable(boss_id)) {
            ApplyBossPrototypeRecord(*rec, *existing);
            continue;
        }
        BossEncounter custom{.boss_id = boss_id, .name = rec->id, .display_name = rec->id, .part_count = 1u};
        custom.parts[0] = BossPartDesc{.name = rec->id, .targetable = true};
        ApplyBossPrototypeRecord(*rec, custom);
        if (custom.parts[0].name.empty()) custom.parts[0].name = custom.display_name;
        (void)registry.Upsert(boss_id, rec->id, std::move(custom));
    }
}

} // namespace bof3::story::boss
