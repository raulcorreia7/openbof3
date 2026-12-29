#include <bof3/extras/dev_room.hpp>

#include <array>

namespace bof3::extras {
namespace {

using Chamber = DevRoomChamber;
using Role = DevRoomEntityRole;

constexpr DevRoomEntitySpec Hub(u32 id, Role role, f32 x, f32 y, StrView name, StrView dlg, u32 pri, u32 acc) {
    return {id, Chamber::CentralHub, role, 0u, {x, y}, name, dlg, pri, acc};
}

constexpr DevRoomEntitySpec Act1(u32 id, u16 enc, f32 x, f32 y, StrView name, StrView dlg, u32 pri, u32 acc) {
    return {id, Chamber::NorthAct1Bosses, Role::BossFight, enc, {x, y}, name, dlg, pri, acc};
}

constexpr DevRoomEntitySpec Mid(u32 id, u16 enc, f32 x, f32 y, StrView name, StrView dlg, u32 pri, u32 acc) {
    return {id, Chamber::EastMidGameBosses, Role::BossFight, enc, {x, y}, name, dlg, pri, acc};
}

constexpr DevRoomEntitySpec End(u32 id, u16 enc, f32 x, f32 y, StrView name, StrView dlg, u32 pri, u32 acc) {
    return {id, Chamber::WestEndgameBosses, Role::BossFight, enc, {x, y}, name, dlg, pri, acc};
}

constexpr DevRoomEntitySpec Arena(u32 id, u16 enc, f32 x, f32 y, StrView name, StrView dlg, u32 pri, u32 acc) {
    return {id, Chamber::SouthEnemyArena, Role::EnemyFight, enc, {x, y}, name, dlg, pri, acc};
}

// clang-format off
constexpr std::array<DevRoomEntitySpec, 49u> kDevRoomRoster{{
    // Central Hub: diegetic NPCs & healing shrine (walk up and interact; zero custom modal menus).
    Hub(9001u, Role::ReturnKeeper,  24.0f, 24.0f, "Return Gatekeeper", "Ready to return to your adventure?",              0xFFD9B84Cu, 0xFF34495Eu),
    Hub(9002u, Role::PartyKeeper,   20.0f, 19.0f, "Nina",              "Party formation updated and everyone healed!",     0xFF70A8F0u, 0xFFF4E49Au),
    Hub(9003u, Role::LevelMentor,   28.0f, 19.0f, "Bunyan",            "Let's sharpen your training tier!",                0xFF8C6239u, 0xFF4F8A4Bu),
    Hub(9004u, Role::GeneArchivist, 20.0f, 22.0f, "Deis",              "All Dragon Genes are now awakened in your pack.",  0xFF9B59B6u, 0xFFF1C40Fu),
    Hub(9005u, Role::ScalingHerald, 28.0f, 22.0f, "Garr",              "Testing your mettle against a new trial.",         0xFF9E3B33u, 0xFFD8D8D8u),
    Hub(9006u, Role::HealShrine,    24.0f, 16.0f, "Camp Brazier",      "Warmth restores everyone's HP and AP.",            0xFFF39C12u, 0xFFE74C3Cu),

    // North Wing: Act I & Childhood Boss Hall (12 story bosses, fight in-place).
    Act1(9101u,  1u, 18.0f,  4.0f, "Gary & Mogu",    "Dauna Mine foreman duo.",    0xFFC0392Bu, 0xFFF39C12u),
    Act1(9102u,  2u, 22.0f,  4.0f, "Nue",            "Beast of Mt. Glaus.",        0xFF8E44ADu, 0xFFD2B4DEu),
    Act1(9103u,  4u, 26.0f,  4.0f, "McNeil Guards",  "Estate gate enforcers.",     0xFF7F8C8Du, 0xFFE67E22u),
    Act1(9104u,  7u, 30.0f,  4.0f, "Torast",         "McNeil Manor sentinel.",     0xFF5D6D7Eu, 0xFFF5B041u),
    Act1(9105u,  8u, 18.0f,  8.0f, "Kassen",         "McNeil roof stalker.",       0xFF34495Eu, 0xFF5DADE2u),
    Act1(9106u, 12u, 22.0f,  8.0f, "Gonger",         "Manor guardian beast.",      0xFFA04000u, 0xFFF7DC6Fu),
    Act1(9107u, 13u, 26.0f,  8.0f, "Balio & Sunder", "Horse-brother enforcers.",   0xFF2980B9u, 0xFFE67E22u),
    Act1(9108u, 14u, 30.0f,  8.0f, "Amalgam",        "Fused syndicate bruiser.",   0xFF1F618Du, 0xFFEC7063u),
    Act1(9109u, 15u, 18.0f, 11.0f, "Rocky",          "Genmel arena brawler.",      0xFF935116u, 0xFFD5D8DCu),
    Act1(9110u, 17u, 22.0f, 11.0f, "Stallion",       "Arena champion steed.",      0xFF7D3C98u, 0xFFF4D03Fu),
    Act1(9111u, 18u, 26.0f, 11.0f, "Garr (Arena)",   "Guardian of the arena.",     0xFF922B21u, 0xFFD5D8DCu),
    Act1(9112u, 21u, 30.0f, 11.0f, "Mutant",         "Momo's tower experiment.",   0xFF1E8449u, 0xFFA3E4D7u),

    // East Wing: Mid-Game & Early Adult Boss Hall (12 story bosses, fight in-place).
    Mid(9201u, 22u, 34.0f, 15.0f, "Assassins",          "Syndicate ambush squad.",    0xFF2C3E50u, 0xFFE74C3Cu),
    Mid(9202u, 23u, 37.0f, 15.0f, "Claw",               "Mt. Zublo flame guardian.",  0xFFB03A2Eu, 0xFFF39C12u),
    Mid(9203u, 24u, 40.0f, 15.0f, "Sunder (Tower)",     "Wyndia pursuit duel.",       0xFF2874A6u, 0xFFF8C471u),
    Mid(9204u, 25u, 43.0f, 15.0f, "Balio (Tower)",      "Wyndia rooftop showdown.",   0xFF1B4F72u, 0xFFE67E22u),
    Mid(9205u, 28u, 34.0f, 20.0f, "Stoll",              "Bridge bandit chief.",       0xFF7E5109u, 0xFFD0D3D4u),
    Mid(9206u, 29u, 37.0f, 20.0f, "Emitai",             "Master of the dark arts.",   0xFF512E5Fu, 0xFFBB8FCEu),
    Mid(9207u, 30u, 40.0f, 20.0f, "Garr (Angel Tower)", "Guardian of the Brood.",     0xFF922B21u, 0xFFF5B041u),
    Mid(9208u, 31u, 43.0f, 20.0f, "Garr (Duel)",        "Honor duel at the summit.",  0xFFA93226u, 0xFFE5E7E9u),
    Mid(9209u, 32u, 34.0f, 25.0f, "Dolphin",            "Lighthouse sea terror.",     0xFF1F618Du, 0xFF85C1E9u),
    Mid(9210u, 33u, 37.0f, 25.0f, "Geist",              "Keeper of the lighthouse.",  0xFF4A235Au, 0xFFE8DAEFu),
    Mid(9211u, 34u, 40.0f, 25.0f, "Mikba",              "Syndicate demon boss.",      0xFF78281Fu, 0xFFF5B041u),
    Mid(9212u, 35u, 43.0f, 25.0f, "Angler",             "Black Ship sea horror.",     0xFF117864u, 0xFF76D7C4u),

    // West Wing: Endgame & Superboss Sanctum (11 story bosses + 2 superbosses, fight in-place).
    End(9301u,  36u,  4.0f, 15.0f, "Ammonite",      "Black Ship hull guardian.",          0xFF148F77u, 0xFFA3E4D7u),
    End(9311u,  37u,  7.0f, 15.0f, "Gazer",         "Container Yard sentinel.",           0xFF6C3483u, 0xFFD7BDE2u),
    End(9303u,  38u, 10.0f, 15.0f, "Elder",         "Ancient Brood spirit.",              0xFF2E4053u, 0xFFF7DC6Fu),
    End(9304u,  40u, 13.0f, 15.0f, "Sample 10",     "Caer Xhan bio-weapon.",              0xFF1E8449u, 0xFF82E0AAu),
    End(9305u,  42u,  4.0f, 19.0f, "Dragon Zombie", "Undead drake of the desert.",        0xFF5B2C6Fu, 0xFFABEBC6u),
    End(9306u,  49u,  7.0f, 19.0f, "Chimera",       "Caer Xhan apex beast.",              0xFFB9770Eu, 0xFFF1948Au),
    End(9307u,  50u, 10.0f, 19.0f, "Dragon Lord",   "Teepo's awakened drake.",            0xFF2E86C1u, 0xFFF4D03Fu),
    End(9308u,  51u, 13.0f, 19.0f, "Insector",      "Myria Station swarm core.",          0xFF196F3Du, 0xFFF9E79Fu),
    End(9309u,  52u,  4.0f, 23.0f, "Arwan",         "Guardian of the station.",           0xFF7B241Cu, 0xFFD7DBDDu),
    End(9310u,  54u,  7.0f, 23.0f, "Teepo",         "Lost brother of the Brood.",         0xFF1F618Du, 0xFFD4AC0Du),
    End(9302u,  55u, 10.0f, 23.0f, "Myria",         "Goddess of Destruction.",            0xFFF4ECF7u, 0xFFD4AC0Du),
    End(9312u, 205u,  4.0f, 26.0f, "Archmage",      "Superboss master of arcane trials.", 0xFF4A235Au, 0xFF5DADE2u),
    End(9313u, 206u, 10.0f, 26.0f, "Berserkr",      "Superboss juggernaut of raw might.", 0xFF922B21u, 0xFFF39C12u),

    // South Wing: Regular Enemy Sparring Arena (5 drills, fight in-place).
    Arena(9401u, 201u, 19.0f, 30.0f, "Eye Goo",       "Classic slime sparring drill.", 0xFF27AE60u, 0xFFABEBC6u),
    Arena(9402u, 202u, 24.0f, 30.0f, "Goblin Scout",  "Agile enemy counter drill.",    0xFF229954u, 0xFFF4D03Fu),
    Arena(9403u, 203u, 29.0f, 30.0f, "Ripper Pack",   "Multi-target AoE spell drill.", 0xFFD35400u, 0xFFFAD7A0u),
    Arena(9404u, 204u, 21.0f, 34.0f, "Guard Platoon", "Armored defense drill.",        0xFF566573u, 0xFFEC7063u),
    Arena(9405u, 207u, 27.0f, 34.0f, "Goo King",      "High-agility rare hunt drill.", 0xFF2980B9u, 0xFFF7DC6Fu),
    Hub(9007u, Role::AudioMixer, 28.0f, 25.0f, "Audio Lab", "Compare the hardware and studio mixes.", 0xFF568BAFu, 0xFFF4E49Au),
}};
// clang-format on

} // namespace

Span<const DevRoomEntitySpec> DevRoomEntities() noexcept {
    return kDevRoomRoster;
}

const DevRoomEntitySpec* FindDevRoomEntity(u32 placement_id) noexcept {
    for (const auto& spec : kDevRoomRoster) {
        if (spec.placement_id == placement_id) return &spec;
    }
    return nullptr;
}

namespace {

constexpr u32 kLabSubRoomWidth = 40u;
constexpr u32 kLabSubRoomHeight = 32u;
constexpr Vec2 kLabReturnDoorPos{50.0f, 53.0f};
constexpr Vec2 kLabDefaultEntrancePos{20.0f, 28.0f};
constexpr Vec2 kDarkLabEntrancePos{30.0f, 15.0f};

constexpr usize kLabStationCount = 9u;
constexpr usize kLabSubRoomCount = 12u;

// clang-format off
constexpr std::array<LabStationSpec, kLabStationCount> kLabStations{{
    {1u, "Monitor",      {50.0f, 36.0f}, 14, "diagnostics"},
    {2u, "GATE",         {50.0f, 20.0f},  0, "areas"},
    {3u, "BOSS",         {75.0f, 40.0f},  2, "bosses"},
    {4u, "ITEM",         {25.0f, 40.0f},  4, "items"},
    {5u, "GENE",         {50.0f, 61.0f},  8, "party"},
    {6u, "VFX",          {25.0f, 20.0f},  6, "abilities"},
    {7u, "Audio Lab",    {75.0f, 20.0f}, -1, "audio_lab"},
    {8u, "Scenario Lab", {75.0f, 61.0f}, -1, "scenario_lab"},
    {9u, "Modder Wing",  {25.0f, 61.0f}, -1, "modder_wing"},
}};

constexpr std::array<LabSubRoomSpec, kLabSubRoomCount> kLabSubRooms{{
    { 1u, "story_boss_coliseum",       "Story Boss Coliseum",          kLabSubRoomWidth, kLabSubRoomHeight, kLabReturnDoorPos, kLabDefaultEntrancePos},
    { 2u, "endgame_superboss_sanctum", "Endgame & Superboss Sanctum",  kLabSubRoomWidth, kLabSubRoomHeight, kLabReturnDoorPos, kLabDefaultEntrancePos},
    { 3u, "armory_shops",              "Armory & Shops",               kLabSubRoomWidth, kLabSubRoomHeight, kLabReturnDoorPos, kLabDefaultEntrancePos},
    { 4u, "sprite_animation_gallery",  "Sprite & Animation Gallery",   kLabSubRoomWidth, kLabSubRoomHeight, kLabReturnDoorPos, kLabDefaultEntrancePos},
    { 5u, "visual_weather_stage",      "Visual & Weather Stage",       kLabSubRoomWidth, kLabSubRoomHeight, kLabReturnDoorPos, kLabDefaultEntrancePos},
    { 6u, "audio_reverb_studio",       "Audio & Reverb Studio",        kLabSubRoomWidth, kLabSubRoomHeight, kLabReturnDoorPos, kLabDefaultEntrancePos},
    { 7u, "localization_ui_lab",       "Localization & UI Lab",        kLabSubRoomWidth, kLabSubRoomHeight, kLabReturnDoorPos, kLabDefaultEntrancePos},
    { 8u, "modder_sandbox",            "Modder Sandbox",               kLabSubRoomWidth, kLabSubRoomHeight, kLabReturnDoorPos, kLabDefaultEntrancePos},
    { 9u, "retail_area_preview",       "Retail Area Preview",          kLabSubRoomWidth, kLabSubRoomHeight, kLabReturnDoorPos, kLabDefaultEntrancePos},
    {10u, "enemy_menagerie",           "Enemy Menagerie",              kLabSubRoomWidth, kLabSubRoomHeight, kLabReturnDoorPos, kLabDefaultEntrancePos},
    {11u, "master_dragon_gene_dojo",   "Master & Dragon Gene Dojo",    kLabSubRoomWidth, kLabSubRoomHeight, kLabReturnDoorPos, kLabDefaultEntrancePos},
    {12u, "dark_lab",                  "Dark Lab Observatory",         kLabSubRoomWidth, kLabSubRoomHeight, kLabReturnDoorPos, kDarkLabEntrancePos},
}};
// clang-format on

} // namespace

Span<const LabStationSpec> LabStations() noexcept {
    return kLabStations;
}

Span<const LabSubRoomSpec> LabSubRooms() noexcept {
    return kLabSubRooms;
}

const LabSubRoomSpec* FindLabSubRoom(u32 room_id) noexcept {
    for (const auto& room : kLabSubRooms) {
        if (room.room_id == room_id) return &room;
    }
    return nullptr;
}

} // namespace bof3::extras
