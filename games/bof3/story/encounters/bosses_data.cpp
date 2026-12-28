// [bof3:boss.registry] Boss encounter catalog (BOSS001..BOSS055).
// Source: bof3-decomp src/overlays/boss/boss001/13/ .. boss055/16/
#include <bof3/story/encounters/bosses.hpp>

#include <array>

namespace bof3::story::boss {
namespace {

constexpr u16 kRecCharred = kGaryMogu.charred_scene_record;
constexpr u16 kRecArena = 0x83u;
constexpr u16 kRecBalioSunder = 0xEEu;
constexpr u16 kRecContestGarr = 0xAAu;
constexpr u16 kRecGarrArena = 0x15Cu;
constexpr u16 kRecDragonLord = 467u;
constexpr u8 kTwoParts = 2u;
constexpr u8 kThreeParts = 3u;
constexpr u8 kFourParts = 4u;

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
    bool has_retreat_hp = false;
    bool has_weretiger_hook = false;
    bool has_floor_charring = false;
    bool has_spin_defeat = false;
    bool emits_overlay_prims = false;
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

constexpr BossPartSpec LayerPart(StrView name, u8 script_id = 0u) noexcept {
    return {.name = name, .script_id = script_id, .targetable = false, .overlay_layer = false};
}

// All 35 boss encounter program definitions (BOSS001..BOSS055).
// Default lifecycle hooks (InitBoss, OnBossEvent, TickBoss, DecideBossEnding) are inherited automatically.
constexpr std::array<BossSpec, kBossCount> kAllBossSpecs{{
    // boss001: Gary & Mogu (Dauna Mine prologue, floor charring)
    {
        .boss_id = 1u,
        .name = "boss001",
        .display_name = "Gary & Mogu",
        .part_count = kTwoParts,
        .parts = {Part("Gary", kRecCharred, 1u), Part("Mogu", kRecCharred, 0u)},
        .has_floor_charring = true,
        .restore_scene_record = kRecCharred,
        .on_event = OnGaryMoguEvent,
    },

    // boss002: Nue (Mt. Glaus retreat + Nue Cave multi-part body)
    {
        .boss_id = 2u,
        .name = "boss002",
        .display_name = "Nue",
        .part_count = kTwoParts,
        .parts = {Part("Nue Body", 0u, 0u), Part("Nue Claws", 0u, 1u)},
        .has_retreat_hp = true,
        .on_tick = TickNueRetreat,
    },

    // boss004: Mine Crew (Miner / Engineer / Foreman)
    {
        .boss_id = 4u,
        .name = "boss004",
        .display_name = "Mine Crew",
        .part_count = kTwoParts,
        .parts = {Part("Miner", kRecCharred, 1u), Part("Foreman", kRecCharred, 1u)},
        .has_floor_charring = true,
        .restore_scene_record = kRecCharred,
    },

    // boss007: Crane Operator
    {
        .boss_id = 7u,
        .name = "boss007",
        .display_name = "Operator",
        .part_count = 1u,
        .parts = {Part("Operator")},
    },

    // boss008: Arena Challengers (Doksen / Galtel / Kassen / Torast)
    {
        .boss_id = 8u,
        .name = "boss008",
        .display_name = "Arena Challengers",
        .part_count = 1u,
        .parts = {Part("Challenger", kRecArena, 0u)},
        .emits_overlay_prims = true,
        .restore_scene_record = kRecArena,
    },

    // boss012: Amalgam (multi-part + aura overlay)
    {
        .boss_id = 12u,
        .name = "boss012",
        .display_name = "Amalgam",
        .part_count = kTwoParts,
        .parts = {Part("Amalgam Core"), OverlayPart("Amalgam Aura", 1u)},
        .emits_overlay_prims = true,
        .on_event = OnAmalgamEvent,
        .on_tick = TickAmalgam,
    },

    // boss013: Balio & Sunder (2-part capture/rescue encounter)
    {
        .boss_id = 13u,
        .name = "boss013",
        .display_name = "Balio & Sunder",
        .part_count = kTwoParts,
        .parts = {Part("Balio", kRecBalioSunder, 0u), Part("Sunder", kRecBalioSunder, 1u)},
        .restore_scene_record = kRecBalioSunder,
        .on_tick = TickBalioSunder,
        .on_ending = DecideBalioSunderEnding,
    },

    // boss014: Rocky
    {
        .boss_id = 14u,
        .name = "boss014",
        .display_name = "Rocky",
        .part_count = 1u,
        .parts = {Part("Rocky")},
    },

    // boss015: Pooch
    {
        .boss_id = 15u,
        .name = "boss015",
        .display_name = "Pooch",
        .part_count = 1u,
        .parts = {Part("Pooch")},
    },

    // boss017: Mutant
    {
        .boss_id = 17u,
        .name = "boss017",
        .display_name = "Mutant",
        .part_count = kThreeParts,
        .parts = {Part("Mutant Core"), Part("Mutant Left"), Part("Mutant Right")},
    },

    // boss018: Cawer / Claw / Patrio
    {
        .boss_id = 18u,
        .name = "boss018",
        .display_name = "Cawer & Claw",
        .part_count = kTwoParts,
        .parts = {Part("Cawer"), Part("Claw")},
    },

    // boss021: Contest Emitai & Golem
    {
        .boss_id = 21u,
        .name = "boss021",
        .display_name = "Emitai",
        .part_count = kTwoParts,
        .parts = {Part("Emitai"), Part("Golem")},
    },

    // boss022: Contest Garr
    {
        .boss_id = 22u,
        .name = "boss022",
        .display_name = "Contest Garr",
        .part_count = 1u,
        .parts = {Part("Garr", kRecContestGarr, 6u)},
        .restore_scene_record = kRecContestGarr,
    },

    // boss023: Bully Gang
    {
        .boss_id = 23u,
        .name = "boss023",
        .display_name = "Bully",
        .part_count = kThreeParts,
        .parts = {Part("Bully Leader"), Part("Bully Left"), Part("Bully Right")},
    },

    // boss024: Stallion (Balio & Sunder fused multi-part boss)
    {
        .boss_id = 24u,
        .name = "boss024",
        .display_name = "Stallion",
        .part_count = kThreeParts,
        .parts = {Part("Stallion Torso"), Part("Balio Head"), Part("Sunder Head")},
        .on_tick = TickStallion,
    },

    // boss025: Beyd Training & Zig Duel
    {
        .boss_id = 25u,
        .name = "boss025",
        .display_name = "Zig Duel",
        .part_count = 1u,
        .parts = {Part("Zig")},
    },

    // boss028: Garr Arena
    {
        .boss_id = 28u,
        .name = "boss028",
        .display_name = "Garr Arena",
        .part_count = 1u,
        .parts = {Part("Garr", kRecGarrArena, 0u)},
        .restore_scene_record = kRecGarrArena,
    },

    // boss029: Dolphin
    {
        .boss_id = 29u,
        .name = "boss029",
        .display_name = "Dolphin",
        .part_count = 1u,
        .parts = {Part("Dolphin")},
    },

    // boss030: Gisshan (Scylla & Charybdis 3-part)
    {
        .boss_id = 30u,
        .name = "boss030",
        .display_name = "Gisshan",
        .part_count = kThreeParts,
        .parts = {Part("Gisshan"), Part("Scylla"), Part("Charybdis")},
    },

    // boss031: Garr (Angel Tower)
    {
        .boss_id = 31u,
        .name = "boss031",
        .display_name = "Garr",
        .part_count = kTwoParts,
        .parts = {Part("Garr"), OverlayPart("Garr Spear", 1u)},
        .on_ending = DecideGarrContestEnding,
    },

    // boss032: Dragon Zombie
    {
        .boss_id = 32u,
        .name = "boss032",
        .display_name = "Dragon Zombie",
        .part_count = 1u,
        .parts = {Part("Dragon Zombie")},
    },

    // boss033: Guardian Dive (retreat HP + dive attack overlay)
    {
        .boss_id = 33u,
        .name = "boss033",
        .display_name = "Guardian",
        .part_count = kTwoParts,
        .parts = {Part("Guardian Body"), OverlayPart("Dive Overlay", 1u)},
        .has_retreat_hp = true,
        .emits_overlay_prims = true,
    },

    // boss034: Mikba + Berserk Rei Weretiger hook + spinning defeat
    {
        .boss_id = 34u,
        .name = "boss034",
        .display_name = "Mikba",
        .part_count = kTwoParts,
        .parts = {Part("Mikba Demon", kMikbaWeretiger.human_form_scene_record, 0u), OverlayPart("Mikba Aura", 1u)},
        .has_weretiger_hook = true,
        .has_spin_defeat = true,
        .emits_overlay_prims = true,
        .restore_scene_record = kMikbaWeretiger.human_form_scene_record,
        .on_event = OnMikbaWeretigerEvent,
        .on_tick = TickMikbaWeretiger,
        .on_ending = DecideMikbaWeretigerEnding,
    },

    // boss035: Gaist
    {
        .boss_id = 35u,
        .name = "boss035",
        .display_name = "Gaist",
        .part_count = kTwoParts,
        .parts = {Part("Gaist"), OverlayPart("Gaist Flame", 1u)},
        .emits_overlay_prims = true,
    },

    // boss036: Angler
    {
        .boss_id = 36u,
        .name = "boss036",
        .display_name = "Angler",
        .part_count = kTwoParts,
        .parts = {Part("Angler Body"), Part("Angler Lure")},
    },

    // boss037: Elder (multi-part body)
    {
        .boss_id = 37u,
        .name = "boss037",
        .display_name = "Elder",
        .part_count = kThreeParts,
        .parts = {Part("Elder Core"), Part("Elder Left Arm"), Part("Elder Right Arm")},
    },

    // boss038: Black Ship Ammonite
    {
        .boss_id = 38u,
        .name = "boss038",
        .display_name = "Ammonite",
        .part_count = kTwoParts,
        .parts = {Part("Ammonite Shell"), Part("Ammonite Tentacles")},
    },

    // boss040: Huge Slug
    {
        .boss_id = 40u,
        .name = "boss040",
        .display_name = "Huge Slug",
        .part_count = 1u,
        .parts = {Part("Huge Slug")},
    },

    // boss042: Sample 4 / Container Boss
    {
        .boss_id = 42u,
        .name = "boss042",
        .display_name = "Sample 4",
        .part_count = 1u,
        .parts = {Part("Sample 4")},
    },

    // boss049: Manmo
    {
        .boss_id = 49u,
        .name = "boss049",
        .display_name = "Manmo",
        .part_count = 1u,
        .parts = {Part("Manmo")},
    },

    // boss050: Elder Archmage (attack effect overlay)
    {
        .boss_id = 50u,
        .name = "boss050",
        .display_name = "Elder Archmage",
        .part_count = kTwoParts,
        .parts = {Part("Archmage Body"), OverlayPart("Attack Overlay", 1u)},
        .emits_overlay_prims = true,
    },

    // boss051: Chimera (multi-part + strike overlay)
    {
        .boss_id = 51u,
        .name = "boss051",
        .display_name = "Chimera",
        .part_count = kThreeParts,
        .parts = {Part("Chimera Body"), Part("Chimera Head"), OverlayPart("Strike Overlay", 2u)},
        .emits_overlay_prims = true,
    },

    // boss052: Teepo (multi-part + cast overlay)
    {
        .boss_id = 52u,
        .name = "boss052",
        .display_name = "Teepo",
        .part_count = kThreeParts,
        .parts = {Part("Teepo Body"), Part("Teepo Wings"), OverlayPart("Cast Overlay", 2u)},
        .emits_overlay_prims = true,
    },

    // boss054: Dragon Lord (multi-part + barrage drop projectile)
    {
        .boss_id = 54u,
        .name = "boss054",
        .display_name = "Dragon Lord",
        .part_count = kThreeParts,
        .parts = {Part("Dragon Lord Core", kRecDragonLord, 0u), Part("Dragon Lord Head", kRecDragonLord, 1u),
                  OverlayPart("Barrage Overlay", 2u)},
        .emits_overlay_prims = true,
        .restore_scene_record = kRecDragonLord,
    },

    // boss055: Myria (4-layer multi-part body + Holocaust overlay)
    {
        .boss_id = 55u,
        .name = "boss055",
        .display_name = "Myria",
        .part_count = kFourParts,
        .parts = {LayerPart("Myria Lower Layer", 0u), LayerPart("Myria Upper Layer", 1u),
                  Part("Myria Core Layer", 0u, 2u), OverlayPart("Myria Holocaust Overlay", 3u)},
        .emits_overlay_prims = true,
        .on_tick = TickMyriaFinal,
    },
}};

[[nodiscard]] BossEncounter ToBossEncounter(const BossSpec& spec) {
    BossEncounter prog{
        .boss_id = spec.boss_id,
        .name = Str{spec.name},
        .display_name = Str{spec.display_name},
        .part_count = spec.part_count,
        .parts = {},
        .has_retreat_hp = spec.has_retreat_hp,
        .has_weretiger_hook = spec.has_weretiger_hook,
        .has_floor_charring = spec.has_floor_charring,
        .has_spin_defeat = spec.has_spin_defeat,
        .emits_overlay_prims = spec.emits_overlay_prims,
        .restore_scene_record = spec.restore_scene_record,
        .on_init = spec.on_init,
        .on_event = spec.on_event,
        .on_tick = spec.on_tick,
        .on_ending = spec.on_ending,
    };
    for (usize i = 0u; i < kMaxBossParts; ++i) {
        prog.parts[i] = BossPartDesc{
            .name = Str{spec.parts[i].name},
            .scene_record = spec.parts[i].scene_record,
            .script_id = spec.parts[i].script_id,
            .targetable = spec.parts[i].targetable,
            .overlay_layer = spec.parts[i].overlay_layer,
        };
    }
    return prog;
}

} // namespace

void RegisterAllBosses(ProgramRegistry<BossEncounter>& registry) {
    for (const BossSpec& spec : kAllBossSpecs) {
        registry.Register(spec.boss_id, spec.name, ToBossEncounter(spec));
    }
}

} // namespace bof3::story::boss
