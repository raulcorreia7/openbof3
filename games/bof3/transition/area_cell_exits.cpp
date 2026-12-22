#include <bof3/domain/world/area_exits.hpp>

namespace {

namespace world = bof3::domain::world;

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kWorldMapEntryAreaCount = 11u;

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void* Port_HookTableBase(const char* name, const volatile void* default_base);
bof3::i8 Scene_TestReturnPoint(bof3::i32 x, bof3::i32 y);
bof3::i32 SYS_TestFlag(const bof3::u8* table, bof3::i32 bit);
const bof3::u8* Area_EncounterFindZoneOf(bof3::i16 x, bof3::i16 y, bof3::u16 area_id);

// NOLINTBEGIN(bugprone-reserved-identifier)
bof3::i8 func_801F2C64__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F4A18__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F2CE4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F2CC0__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F2E80__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3F68__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F2C04__emi_etc_game_00(void);
bof3::i8 func_801F2C98__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3A6C__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3210__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3CD4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3944__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F2DB4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 Area_BlackShipStepTrigger(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F42F4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3D78__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F43DC__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F2C9C__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F2F58__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F53A4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3CF0__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 Area_TeepoStepHook(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F4FA4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3F2C__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F33E4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3658__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F3118__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
bof3::i8 Area_CheckDesertCampBoundary(bof3::i32 x, bof3::i32 y);
bof3::i8 func_801F41F4__emi_etc_game_00(bof3::i32 x, bof3::i32 y);
// NOLINTEND(bugprone-reserved-identifier)

extern bof3::u8 g_Game[];
extern bof3::u8 g_GameArea[];
extern bof3::u8 g_SaveData[];
extern const bof3::u16 g_WorldMapEntryAreaIds[];
extern const bof3::u8 g_AreaMusicChoices[];
extern bof3::u8* const g_AreaLoads[];
} // extern "C"

bof3::u8* scratchpad() noexcept {
    return static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
}

const bof3::u8* current_area_load() noexcept {
    const auto* const* loads = static_cast<const bof3::u8* const*>(
        Port_HookTableBase("area_loads", static_cast<const volatile void*>(g_AreaLoads)));
    const auto area_id = world::read_at<bof3::u16>(g_GameArea, world::kGameAreaIdOffset);
    return loads[area_id];
}

const bof3::u8* music_choices_table() noexcept {
    return static_cast<const bof3::u8*>(Port_HookTableBase("area_music", g_AreaMusicChoices));
}

constexpr world::CellHookEntry kCellHookTable[] = {
    {0x24u, &func_801F2C64__emi_etc_game_00},
    {0x2Au, &func_801F4A18__emi_etc_game_00},
    {0x2Eu, &func_801F2CE4__emi_etc_game_00},
    {0x31u, &func_801F2CC0__emi_etc_game_00},
    {0x3Bu, &func_801F2E80__emi_etc_game_00},
    {0x4Bu, &func_801F3F68__emi_etc_game_00},
    {0x61u, &func_801F2C98__emi_etc_game_00},
    {0x64u, &func_801F3A6C__emi_etc_game_00},
    {0x69u, &func_801F3210__emi_etc_game_00},
    {0x6Au, &func_801F3CD4__emi_etc_game_00},
    {0x70u, &func_801F3944__emi_etc_game_00},
    {0x74u, &func_801F2DB4__emi_etc_game_00},
    {0x87u, &Area_BlackShipStepTrigger},
    {0x8Cu, &func_801F42F4__emi_etc_game_00},
    {0x8Fu, &func_801F3D78__emi_etc_game_00},
    {0x91u, &func_801F43DC__emi_etc_game_00},
    {0x92u, &func_801F2C9C__emi_etc_game_00},
    {0x96u, &func_801F2F58__emi_etc_game_00},
    {0xAAu, &func_801F53A4__emi_etc_game_00},
    {0xABu, &func_801F3CF0__emi_etc_game_00},
    {0xACu, &Area_TeepoStepHook},
    {0xAEu, &func_801F4FA4__emi_etc_game_00},
    {0xAFu, &func_801F3F2C__emi_etc_game_00},
    {0xB0u, &func_801F33E4__emi_etc_game_00},
    {0xB1u, &func_801F33E4__emi_etc_game_00},
    {0xB2u, &func_801F33E4__emi_etc_game_00},
    {0xB3u, &func_801F33E4__emi_etc_game_00},
    {0xB4u, &func_801F33E4__emi_etc_game_00},
    {0xB5u, &func_801F33E4__emi_etc_game_00},
    {0xB6u, &func_801F33E4__emi_etc_game_00},
    {0xB7u, &func_801F33E4__emi_etc_game_00},
    {0xB8u, &func_801F33E4__emi_etc_game_00},
    {0xB9u, &func_801F33E4__emi_etc_game_00},
    {0xBFu, &func_801F3658__emi_etc_game_00},
    {0xC0u, &func_801F3118__emi_etc_game_00},
    {0xC1u, &Area_CheckDesertCampBoundary},
    {0xC5u, &func_801F41F4__emi_etc_game_00},
};

} // namespace

extern "C" {

bof3::i8 Area_RunCellHook(bof3::i32 entry_x, bof3::i32 entry_y) {
    const auto area_id = world::read_at<bof3::u16>(g_GameArea, world::kGameAreaIdOffset);
    const std::span<const world::CellHookEntry> entries{kCellHookTable,
                                                        sizeof(kCellHookTable) / sizeof(kCellHookTable[0])};
    return world::run_cell_hook(entry_x, entry_y, area_id, &Scene_TestReturnPoint, &func_801F2C04__emi_etc_game_00,
                                entries);
}

bof3::i32 Area_RequestLinkAtCell(bof3::i32 cell_x, bof3::i32 cell_y) {
    const world::LinkRequestContext ctx{
        .game = g_Game,
        .game_area = g_GameArea,
        .scratchpad = scratchpad(),
        .save_data = g_SaveData,
        .area_load = current_area_load(),
        .world_map_area_ids = {g_WorldMapEntryAreaIds, kWorldMapEntryAreaCount},
        .music_choices = music_choices_table(),
        .test_flag = &SYS_TestFlag,
        .find_zone = &Area_EncounterFindZoneOf,
    };
    return world::request_link_at_cell(cell_x, cell_y, ctx);
}

void Area_PickEntryRequestType(void) {
    world::pick_entry_request_type(g_GameArea, {g_WorldMapEntryAreaIds, kWorldMapEntryAreaCount});
}

bof3::u8 Area_GetZoneType(bof3::i16 map_x, bof3::i16 map_y) {
    const auto area_id = world::read_at<bof3::u16>(g_GameArea, world::kGameAreaIdOffset);
    return Area_EncounterFindZoneOf(map_x, map_y, area_id)[5];
}

void Area_SelectEntryMusic(bof3::i16 x, bof3::i16 y, bof3::u16 type) {
    world::select_entry_music(x, y, type, g_Game, g_GameArea, g_SaveData, music_choices_table(),
                              &Area_EncounterFindZoneOf, &SYS_TestFlag);
}

} // extern "C"
