// [bof3:boss.registry] Clean-room boss encounter catalog (BOSS001..BOSS055).
#include <bof3/story/encounters/bosses.hpp>

#include <array>

namespace bof3::story::boss {
namespace {

constexpr u16 kRecCharred = 0x5Fu;
constexpr u16 kRecArena = 0x83u;
constexpr u16 kRecBalioSunder = 0xEEu;
constexpr u16 kRecContestGarr = 0xAAu;
constexpr u16 kRecGarrArena = 0x15Cu;
constexpr u16 kRecDragonLord = 467u;
constexpr u8 kTwoParts = 2u;
constexpr u8 kThreeParts = 3u;
constexpr u8 kFourParts = 4u;

constexpr BossPartDesc kPartNone{};

constexpr BossPartDesc MakePart(StrView name, u16 scene_record = 0u, u8 script_id = 0u, bool targetable = true,
                                bool overlay_layer = false) noexcept {
    return BossPartDesc{
        .name = name,
        .scene_record = scene_record,
        .script_id = script_id,
        .targetable = targetable,
        .overlay_layer = overlay_layer,
    };
}

// All 35 boss encounter program definitions (BOSS001..BOSS055).
constexpr std::array<BossOverlayProgram, kBossOverlayCount> kAllBossPrograms{{
    // boss001: Gary & Mogu (Dauna Mine prologue, floor charring)
    {
        .boss_id = 1u,
        .name = "boss001",
        .display_name = "Gary & Mogu",
        .part_count = kTwoParts,
        .parts = {MakePart("Gary", kRecCharred, 1u), MakePart("Mogu", kRecCharred, 0u), kPartNone, kPartNone},
        .has_floor_charring = true,
        .restore_scene_record = kRecCharred,
        .on_init = BossSharedInit,
        .on_event = Boss001OnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss002: Nue (Mt. Glaus retreat + Nue Cave multi-part body)
    {
        .boss_id = 2u,
        .name = "boss002",
        .display_name = "Nue",
        .part_count = kTwoParts,
        .parts = {MakePart("Nue Body", 0u, 0u), MakePart("Nue Claws", 0u, 1u), kPartNone, kPartNone},
        .has_retreat_hp = true,
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = Boss002OnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss004: Mine Crew (Miner / Engineer / Foreman)
    {
        .boss_id = 4u,
        .name = "boss004",
        .display_name = "Mine Crew",
        .part_count = kTwoParts,
        .parts = {MakePart("Miner", kRecCharred, 1u), MakePart("Foreman", kRecCharred, 1u), kPartNone, kPartNone},
        .has_floor_charring = true,
        .restore_scene_record = kRecCharred,
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss007: Crane Operator
    {
        .boss_id = 7u,
        .name = "boss007",
        .display_name = "Operator",
        .part_count = 1u,
        .parts = {MakePart("Operator"), kPartNone, kPartNone, kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss008: Arena Challengers (Doksen / Galtel / Kassen / Torast)
    {
        .boss_id = 8u,
        .name = "boss008",
        .display_name = "Arena Challengers",
        .part_count = 1u,
        .parts = {MakePart("Challenger", kRecArena, 0u), kPartNone, kPartNone, kPartNone},
        .emits_overlay_prims = true,
        .restore_scene_record = kRecArena,
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss012: Amalgam (multi-part + POLY_FT4/SPRT overlay)
    {
        .boss_id = 12u,
        .name = "boss012",
        .display_name = "Amalgam",
        .part_count = kTwoParts,
        .parts = {MakePart("Amalgam Core"), MakePart("Amalgam Aura", 0u, 1u, false, true), kPartNone, kPartNone},
        .emits_overlay_prims = true,
        .on_init = BossSharedInit,
        .on_event = Boss012OnEvent,
        .on_tick = Boss012OnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss013: Balio & Sunder (2-part capture/rescue encounter)
    {
        .boss_id = 13u,
        .name = "boss013",
        .display_name = "Balio & Sunder",
        .part_count = kTwoParts,
        .parts = {MakePart("Balio", kRecBalioSunder, 0u), MakePart("Sunder", kRecBalioSunder, 1u), kPartNone,
                  kPartNone},
        .restore_scene_record = kRecBalioSunder,
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = Boss013OnTick,
        .on_ending = Boss013OnEnding,
    },

    // boss014: Rocky
    {
        .boss_id = 14u,
        .name = "boss014",
        .display_name = "Rocky",
        .part_count = 1u,
        .parts = {MakePart("Rocky"), kPartNone, kPartNone, kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss015: Pooch
    {
        .boss_id = 15u,
        .name = "boss015",
        .display_name = "Pooch",
        .part_count = 1u,
        .parts = {MakePart("Pooch"), kPartNone, kPartNone, kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss017: Mutant
    {
        .boss_id = 17u,
        .name = "boss017",
        .display_name = "Mutant",
        .part_count = kThreeParts,
        .parts = {MakePart("Mutant Core"), MakePart("Mutant Left"), MakePart("Mutant Right"), kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss018: Cawer / Claw / Patrio
    {
        .boss_id = 18u,
        .name = "boss018",
        .display_name = "Cawer & Claw",
        .part_count = kTwoParts,
        .parts = {MakePart("Cawer"), MakePart("Claw"), kPartNone, kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss021: Contest Emitai & Golem
    {
        .boss_id = 21u,
        .name = "boss021",
        .display_name = "Emitai",
        .part_count = kTwoParts,
        .parts = {MakePart("Emitai"), MakePart("Golem"), kPartNone, kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss022: Contest Garr
    {
        .boss_id = 22u,
        .name = "boss022",
        .display_name = "Contest Garr",
        .part_count = 1u,
        .parts = {MakePart("Garr", kRecContestGarr, 6u), kPartNone, kPartNone, kPartNone},
        .restore_scene_record = kRecContestGarr,
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss023: Bully Gang
    {
        .boss_id = 23u,
        .name = "boss023",
        .display_name = "Bully",
        .part_count = kThreeParts,
        .parts = {MakePart("Bully Leader"), MakePart("Bully Left"), MakePart("Bully Right"), kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss024: Stallion (Balio & Sunder fused multi-part boss)
    {
        .boss_id = 24u,
        .name = "boss024",
        .display_name = "Stallion",
        .part_count = kThreeParts,
        .parts = {MakePart("Stallion Torso"), MakePart("Balio Head"), MakePart("Sunder Head"), kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = Boss024OnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss025: Beyd Training & Zig Duel
    {
        .boss_id = 25u,
        .name = "boss025",
        .display_name = "Zig Duel",
        .part_count = 1u,
        .parts = {MakePart("Zig"), kPartNone, kPartNone, kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss028: Garr Arena
    {
        .boss_id = 28u,
        .name = "boss028",
        .display_name = "Garr Arena",
        .part_count = 1u,
        .parts = {MakePart("Garr", kRecGarrArena, 0u), kPartNone, kPartNone, kPartNone},
        .restore_scene_record = kRecGarrArena,
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss029: Dolphin
    {
        .boss_id = 29u,
        .name = "boss029",
        .display_name = "Dolphin",
        .part_count = 1u,
        .parts = {MakePart("Dolphin"), kPartNone, kPartNone, kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss030: Gisshan (Scylla & Charybdis 3-part)
    {
        .boss_id = 30u,
        .name = "boss030",
        .display_name = "Gisshan",
        .part_count = kThreeParts,
        .parts = {MakePart("Gisshan"), MakePart("Scylla"), MakePart("Charybdis"), kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss031: Garr (Angel Tower)
    {
        .boss_id = 31u,
        .name = "boss031",
        .display_name = "Garr",
        .part_count = kTwoParts,
        .parts = {MakePart("Garr"), MakePart("Garr Spear", 0u, 1u, false, true), kPartNone, kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = Boss031OnEnding,
    },

    // boss032: Dragon Zombie
    {
        .boss_id = 32u,
        .name = "boss032",
        .display_name = "Dragon Zombie",
        .part_count = 1u,
        .parts = {MakePart("Dragon Zombie"), kPartNone, kPartNone, kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss033: Guardian Dive (retreat HP + dive attack overlay)
    {
        .boss_id = 33u,
        .name = "boss033",
        .display_name = "Guardian",
        .part_count = kTwoParts,
        .parts = {MakePart("Guardian Body"), MakePart("Dive Overlay", 0u, 1u, false, true), kPartNone, kPartNone},
        .has_retreat_hp = true,
        .emits_overlay_prims = true,
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss034: Mikba + Berserk Rei Weretiger hook + spinning defeat
    {
        .boss_id = 34u,
        .name = "boss034",
        .display_name = "Mikba",
        .part_count = kTwoParts,
        .parts = {MakePart("Mikba Demon", kBoss034HumanFormSceneRecord, 0u),
                  MakePart("Mikba Aura", 0u, 1u, false, true), kPartNone, kPartNone},
        .has_weretiger_hook = true,
        .has_spin_defeat = true,
        .emits_overlay_prims = true,
        .restore_scene_record = kBoss034HumanFormSceneRecord,
        .on_init = BossSharedInit,
        .on_event = Boss034OnEvent,
        .on_tick = Boss034OnTick,
        .on_ending = Boss034OnEnding,
    },

    // boss035: Gaist
    {
        .boss_id = 35u,
        .name = "boss035",
        .display_name = "Gaist",
        .part_count = kTwoParts,
        .parts = {MakePart("Gaist"), MakePart("Gaist Flame", 0u, 1u, false, true), kPartNone, kPartNone},
        .emits_overlay_prims = true,
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss036: Angler
    {
        .boss_id = 36u,
        .name = "boss036",
        .display_name = "Angler",
        .part_count = kTwoParts,
        .parts = {MakePart("Angler Body"), MakePart("Angler Lure"), kPartNone, kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss037: Elder (multi-part body)
    {
        .boss_id = 37u,
        .name = "boss037",
        .display_name = "Elder",
        .part_count = kThreeParts,
        .parts = {MakePart("Elder Core"), MakePart("Elder Left Arm"), MakePart("Elder Right Arm"), kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss038: Black Ship Ammonite
    {
        .boss_id = 38u,
        .name = "boss038",
        .display_name = "Ammonite",
        .part_count = kTwoParts,
        .parts = {MakePart("Ammonite Shell"), MakePart("Ammonite Tentacles"), kPartNone, kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss040: Huge Slug
    {
        .boss_id = 40u,
        .name = "boss040",
        .display_name = "Huge Slug",
        .part_count = 1u,
        .parts = {MakePart("Huge Slug"), kPartNone, kPartNone, kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss042: Sample 4 / Container Boss
    {
        .boss_id = 42u,
        .name = "boss042",
        .display_name = "Sample 4",
        .part_count = 1u,
        .parts = {MakePart("Sample 4"), kPartNone, kPartNone, kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss049: Manmo
    {
        .boss_id = 49u,
        .name = "boss049",
        .display_name = "Manmo",
        .part_count = 1u,
        .parts = {MakePart("Manmo"), kPartNone, kPartNone, kPartNone},
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss050: Elder Archmage (attack effect overlay)
    {
        .boss_id = 50u,
        .name = "boss050",
        .display_name = "Elder Archmage",
        .part_count = kTwoParts,
        .parts = {MakePart("Archmage Body"), MakePart("Attack Overlay", 0u, 1u, false, true), kPartNone, kPartNone},
        .emits_overlay_prims = true,
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss051: Chimera (multi-part + strike overlay)
    {
        .boss_id = 51u,
        .name = "boss051",
        .display_name = "Chimera",
        .part_count = kThreeParts,
        .parts = {MakePart("Chimera Body"), MakePart("Chimera Head"), MakePart("Strike Overlay", 0u, 2u, false, true),
                  kPartNone},
        .emits_overlay_prims = true,
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss052: Teepo (multi-part + cast overlay)
    {
        .boss_id = 52u,
        .name = "boss052",
        .display_name = "Teepo",
        .part_count = kThreeParts,
        .parts = {MakePart("Teepo Body"), MakePart("Teepo Wings"), MakePart("Cast Overlay", 0u, 2u, false, true),
                  kPartNone},
        .emits_overlay_prims = true,
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss054: Dragon Lord (multi-part + barrage drop projectile)
    {
        .boss_id = 54u,
        .name = "boss054",
        .display_name = "Dragon Lord",
        .part_count = kThreeParts,
        .parts = {MakePart("Dragon Lord Core", kRecDragonLord, 0u), MakePart("Dragon Lord Head", kRecDragonLord, 1u),
                  MakePart("Barrage Overlay", 0u, 2u, false, true), kPartNone},
        .emits_overlay_prims = true,
        .restore_scene_record = kRecDragonLord,
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = BossSharedOnTick,
        .on_ending = BossSharedOnEnding,
    },

    // boss055: Myria (4-layer multi-part body + Holocaust overlay)
    {
        .boss_id = 55u,
        .name = "boss055",
        .display_name = "Myria",
        .part_count = kFourParts,
        .parts = {MakePart("Myria Lower Layer", 0u, 0u, false, false),
                  MakePart("Myria Upper Layer", 0u, 1u, false, false),
                  MakePart("Myria Core Layer", 0u, 2u, true, false),
                  MakePart("Myria Holocaust Overlay", 0u, 3u, false, true)},
        .emits_overlay_prims = true,
        .on_init = BossSharedInit,
        .on_event = BossSharedOnEvent,
        .on_tick = Boss055OnTick,
        .on_ending = BossSharedOnEnding,
    },
}};

} // namespace

void RegisterAllBossPrograms(ProgramRegistry<BossOverlayProgram>& registry) {
    for (const BossOverlayProgram& prog : kAllBossPrograms) {
        registry.Register(prog.boss_id, prog.name, prog);
    }
}

} // namespace bof3::story::boss
