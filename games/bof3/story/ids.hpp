#pragma once

// [bof3:story.ids] Strongly-typed story IDs, progression flags, audio cues, and cell coordinates.

#include <engine/core/scalars.hpp>

#include <type_traits>
#include <utility>

namespace bof3::story {

using ::core::u16;
using ::core::u32;

struct Cell {
    u16 x = 0u;
    u16 y = 0u;

    [[nodiscard]] constexpr bool operator==(const Cell&) const noexcept = default;
};

template <typename EnumT>
    requires std::is_enum_v<EnumT>
[[nodiscard]] constexpr auto Id(EnumT value) noexcept {
    return std::to_underlying(value);
}

// Story chapters (SCENA00..SCENA19).
enum class Chapter : u32 {
    DaunaMine = 0u,
    CedarWoods = 1u,
    McNeilManor = 2u,
    Wyndia = 3u,
    MomoTower = 4u,
    Contest = 5u,
    Rhapala = 6u,
    AngelTower = 7u,
    AdultTimeskip = 8u,
    HiddenFactory = 9u,
    SeaAndGuild = 10u,
    ShisuVoyage = 11u,
    BlackShip = 12u,
    Dragnier = 13u,
    DesertCaerXhan = 14u,
    MyriaStation = 15u,
    AdultTransition = 16u,
    EndingCredits = 17u,
    PostGameRematch = 18u,
    NewGamePlus = 19u,
    None = 0xFFFFFFFFu,
};

// Story and landmark areas (AREA000..AREA200).
enum class Area : u32 {
    McNeilVillage = 0u,
    McNeilFarm = 1u,
    McNeilManorRoofAct1 = 5u,
    CedarWoodsBunyan = 8u,
    CedarWoodsBalioSunder = 11u,
    OgreRoad = 12u,
    GarrTemple = 13u,
    McNeilManorArea = 15u,
    DaunaMineEntrance = 23u,
    DaunaMineWhelp = 24u,
    DaunaMineWorker = 25u,
    DaunaMineTrain = 26u,
    McNeilManorCourtyard = 26u,
    CedarWoodsWake = 27u,
    CedarWoodsHouse = 27u,
    McNeilManor = 27u,
    CedarWoodsTrail = 28u,
    McNeilManorRoof = 28u,
    BunyanHut = 29u,
    DaunaMineGarr = 32u,
    WyndiaLower = 37u,
    WyndiaCastle = 39u,
    MomoTowerFirstFloor = 40u,
    WyndiaCastleBasement = 41u,
    MomoTowerOutside = 42u,
    WyndiaWorldMap = 45u,
    MomoTowerTop = 48u,
    Plant = 49u,
    Dump = 52u,
    RocketLanding = 54u,
    WyndianCatacombs = 56u,
    RhapalaEntrance = 57u,
    MaekyssGorge = 67u,
    MountBoumoreSecond = 71u,
    UrkanTapa = 74u,
    LighthouseInside = 77u,
    ContestOuter = 78u,
    ContestFirstFight = 79u,
    ContestGarrFight = 80u,
    ContestEmitaiFight = 81u,
    AngelTowerLower = 84u,
    AngelTowerGarrFight = 85u,
    BeydTraining = 92u,
    MountBoumoreFirst = 99u,
    WyndiaBasementTeleporter = 100u,
    MountZubloGisshan = 103u,
    TidalCavesInner = 106u,
    TidalCavesInnerTidal = 107u,
    DaunaMineAdult = 108u,
    EmitaiHouse = 116u,
    HiddenFactorySlug = 119u,
    CliffGaist = 120u,
    YggdrasilWyndia = 122u,
    SteelGrave = 127u,
    MachineGuildDock = 128u,
    ParchShisu = 130u,
    ZigBoat = 131u,
    BlackShipAmmonite = 134u,
    BlackShipBoost = 136u,
    DragnierSurface = 143u,
    DragnierElder = 144u,
    ContainerYard = 146u,
    CaerXhanLift = 148u,
    CaerXhanLiftRide = 149u,
    Oasis = 150u,
    MyriaWorkers = 167u,
    EdenTeepo = 172u,
    MyriaAfterSamples = 173u,
    MyriaStationRoom = 174u,
    DesertOfDeath = 189u,
    DesertManmo = 196u,
    MyriaChimera = 197u,
    MyriaFight = 198u,
    EndGameSave = 199u,
    EndGameEpilogue = 200u,
    None = 0xFFFFFFFFu,
};

// Story progression flags across Act 1, Childhood, Adult, Ending, and Clear Save.
enum class StoryFlag : u32 {
    None = 0u,

    // Act 1: Dauna Mine & Cedar Woods
    WhelpAwakened = 0x0001u,
    GaryMoguDefeated = 0x0002u,
    MineEscaped = 0x0003u,
    TrainDerailed = 0x0004u,
    ClearSaveComplete = 146u,
    CedarHouseWoken = 0x0101u,
    CedarAmbushCleared = 0x0102u,
    BunyanPlateReceived = 0x0103u,
    NueDefeated = 0x0104u,
    McNeilRoofEscaped = 0x0105u,

    // Childhood: McNeil Manor -> Angel Tower
    ManorApproach = 0x0201u,
    AmalgamDefeated = 0x0202u,
    BalioSunderAmbush = 0x0203u,
    ReiTeepoSplit = 0x0204u,
    BunyanRecovered = 0x0205u,
    CastleEscaped = 0x0301u,
    HideSeekCleared = 0x0302u,
    CatacombsCleared = 0x0303u,
    BoumoreCrossed = 0x0304u,
    TowerEntered = 0x0401u,
    RocketLaunched = 0x0402u,
    MutantDefeated = 0x0403u,
    PecoBorn = 0x0404u,
    PrelimsCleared = 0x0501u,
    EmitaiDefeated = 0x0502u,
    GarrJoined = 0x0503u,
    StallionDefeated = 0x0504u,
    BeydCleared = 0x0601u,
    BeaconLit = 0x0602u,
    GazerDefeated = 0x0603u,
    ZubloCleared = 0x0604u,
    UrkanCleared = 0x0701u,
    DolphinDefeated = 0x0702u,
    TowerDoorOpened = 0x0703u,
    ChildhoodComplete = 0x0704u,

    // Adult: Timeskip -> Myria Station & NG+
    AdultZombieDragonCleared = 0x0801u,
    AdultReiReunited = 0x0802u,
    AdultGarrTempleCleared = 0x0803u,
    HiddenFactoryCleared = 0x0901u,
    YggdrasilCommuneDone = 0x0902u,
    GaistDefeated = 0x0A01u,
    ShipPartsComplete = 0x0A02u,
    ShisuDishServed = 0x0B01u,
    ZigBoatCrossed = 0x0B02u,
    BlackShipBoostCleared = 0x0C01u,
    AmmoniteDefeated = 0x0C02u,
    ContainerYardCleared = 0x0D01u,
    DragnierElderDefeated = 0x0D02u,
    DesertCrossed = 0x0E01u,
    CaerXhanLiftCleared = 0x0E02u,
    MyriaChimeraDefeated = 0x0F01u,
    MyriaTeepoDefeated = 0x0F02u,
    EndingBadAccepted = 0x0F03u,
    MyriaFinalDefeated = 0x0F04u,
    MyriaEscapeComplete = 0x0F05u,
    EndingGoodComplete = 0x1101u,
    CreditsRollComplete = 0x1102u,
    NewGamePlusArmed = 0x1301u,
};

enum class Bgm : u32 {
    None = 0u,
    TitleSetup = 0x01u,
    MineTheme = 2u,
    CedarWoods = 7u,
    McNeilNight = 9u,
    McNeilManor = 10u,
    Wyndia = 12u,
    MomoTower = 15u,
    Contest = 18u,
    Rhapala = 22u,
    AngelTower = 25u,
    AdultMine = 0x30u,
    Factory = 0x35u,
    GuildDock = 0x3Au,
    SeaVoyage = 0x3Eu,
    BlackShip = 0x42u,
    Dragnier = 0x48u,
    Desert = 0x4Cu,
    MyriaStation = 0x52u,
    ClearSave = 0x6Fu,
    Ending = 0x96u,
};

enum class Sfx : u32 {
    None = 0u,
    CageRattle = 3u,
    RocketLaunch = 14u,
    CollapseShake = 0x24u,
    BoostPulse = 0x28u,
};

enum class Encounter : u32 {
    None = 0u,
    GaryMogu = 1u,
    Miners = 2u,
    Nue = 3u,
    BalioSunder = 4u,
    Amalgam = 12u,
    BalioSunderCapture = 13u,
    BalioSunderRescue = 16u,
    Mutant = 17u,
    ContestPrelim = 18u,
    ContestEmitai = 21u,
    ContestGarr = 22u,
    Stallion = 24u,
    BeydZigDuel = 27u,
    Gazer = 28u,
    Dolphin = 29u,
    Gisshan = 30u,
    GarrAngelTower = 31u,
    ZombieDragon = 0x20u,
    HugeSlug = 0x24u,
    Gaist = 0x28u,
    Ammonite = 0x2Cu,
    Elder = 0x30u,
    Manmo = 0x34u,
    Chimera = 0x38u,
    TeepoDragonLord = 0x3Cu,
    MyriaFinal = 0x3Fu,
};

enum class PartyPreset : u32 {
    None = 0u,
    RyuSolo = 1u,
    YoungRyuTeepoRei = 1u,
    RyuNina = 2u,
    RyuNinaMomo = 3u,
    WithPeco = 4u,
    WithGarr = 5u,
    WhelpSolo = 6u,
    AdultCore = 8u,
    GarrFlashback = 9u,
};

struct Location {
    Area area = Area::None;
    Cell cell{};

    [[nodiscard]] constexpr bool operator==(const Location&) const noexcept = default;
};

// Named story warp destinations (single source of truth for chapters and clear-save spawn).
struct StoryLocations {
    Location dauna_mine_entrance{Area::DaunaMineEntrance, {10u, 10u}};
    Location cedar_woods_wake{Area::CedarWoodsWake, {10u, 10u}};
    Location machine_guild_dock{Area::MachineGuildDock, {32u, 18u}};
    Location black_ship_boost{Area::BlackShipBoost, {22u, 12u}};
    Location dragnier_surface{Area::DragnierSurface, {15u, 33u}};
    Location desert_start{Area::DesertOfDeath, {24u, 23u}};
    Location myria_workers{Area::MyriaWorkers, {20u, 18u}};
    Location end_game_save{Area::EndGameSave, {182u, 18u}};
};

inline constexpr StoryLocations kLocations{};

} // namespace bof3::story
