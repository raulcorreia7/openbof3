// [bof3:area.dauna_mine_whelp] Source: AREA000..AREA029 / AREA024 (emi/area/area024/00 :: AREA_ID_DAUNA_MINE_WHELP)
#include <bof3/story/data/area_program.hpp>

#include <array>

namespace bof3::story {
namespace {

constexpr u32 Flag(AreaFeatureFlags f) noexcept {
    return static_cast<u32>(f);
}

constexpr i16 kDefaultPitch = -682;
constexpr i16 kInteriorPitch = -560;
constexpr i16 kDefaultYaw = 512;
constexpr u16 kDaunaCharX = 99u;
constexpr u16 kDaunaCharY = 20u;
constexpr u16 kDaunaCharPal = 20u;
constexpr u32 kEventEnterPrefix = 0x1000u;
constexpr u32 kEventFishingTick = 0x2000u;
constexpr u32 kFrameByteMask = 0xFFu;
constexpr u32 kAreaIdDaunaMineWhelp = 24u;

struct AreaDescriptor {
    u32 id;
    StrView name;
    StrView display_name;
    u32 features;
    AreaCameraRail rail;
};

constexpr std::array<AreaDescriptor, kAct1AreaCount> kAct1Descriptors{{
    {0u, "area000", "McNeil Village", Flag(AreaFeatureFlags::Village), {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {1u, "area001", "McNeil Farm", Flag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {2u, "area002", "McNeil House 1", Flag(AreaFeatureFlags::Interior), {0, 24, 0, 24, kInteriorPitch, kDefaultYaw}},
    {3u, "area003", "McNeil Manor Gate", Flag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {4u, "area004", "McNeil House 2", Flag(AreaFeatureFlags::Interior), {0, 24, 0, 24, kInteriorPitch, kDefaultYaw}},
    {5u, "area005", "McNeil Manor Roof", Flag(AreaFeatureFlags::Dungeon), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {6u,
     "area006",
     "McNeil Manor Courtyard",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {7u, "area007", "McNeil Manor Hall", Flag(AreaFeatureFlags::Interior), {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {8u,
     "area008",
     "Overworld Bridge",
     Flag(AreaFeatureFlags::HasCameraRails) | Flag(AreaFeatureFlags::HasWorldReload),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {9u,
     "area009",
     "McNeil Manor Cellar",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {10u, "area010", "Mt. Glaus Foot", Flag(AreaFeatureFlags::Dungeon), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {11u, "area011", "Mt. Glaus Trail", Flag(AreaFeatureFlags::Dungeon), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {12u, "area012", "Mt. Glaus Cave", Flag(AreaFeatureFlags::Dungeon), {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {13u, "area013", "Mt. Glaus Summit", Flag(AreaFeatureFlags::Dungeon), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {14u, "area014", "Wyndia Outskirts", Flag(AreaFeatureFlags::Village), {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {15u, "area015", "Wyndia Gate", Flag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {16u, "area016", "Wyndia Town", Flag(AreaFeatureFlags::Village), {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {17u, "area017", "Wyndia Inn", Flag(AreaFeatureFlags::Interior), {0, 24, 0, 24, kInteriorPitch, kDefaultYaw}},
    {18u,
     "area018",
     "Wyndia Castle Hall",
     Flag(AreaFeatureFlags::Interior),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {19u,
     "area019",
     "Wyndia Throne Room",
     Flag(AreaFeatureFlags::Interior),
     {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {20u,
     "area020",
     "Wyndia Catacombs 1",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {21u,
     "area021",
     "Wyndia Catacombs 2",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {22u, "area022", "Dauna Mine Outer", Flag(AreaFeatureFlags::Dungeon), {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {23u,
     "area023",
     "Dauna Mine Entrance",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {24u,
     "area024",
     "Dauna Mine Whelp Chamber",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 128, 0, 128, kDefaultPitch, kDefaultYaw}},
    {25u,
     "area025",
     "Dauna Mine Worker Shaft",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 96, 0, 96, kDefaultPitch, kDefaultYaw}},
    {26u,
     "area026",
     "Dauna Mine Rail",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 96, 0, 96, kDefaultPitch, kDefaultYaw}},
    {27u,
     "area027",
     "Cedar Woods House",
     Flag(AreaFeatureFlags::Interior) | Flag(AreaFeatureFlags::HasWallTrail),
     {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {28u, "area028", "Cedar Woods Trail", Flag(AreaFeatureFlags::Dungeon), {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {29u, "area029", "Bunyan's Hut", Flag(AreaFeatureFlags::Interior), {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {30u, "area030", "Fishing Spot", Flag(AreaFeatureFlags::HasFishing), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {31u,
     "area031",
     "Cedar Woods Clearing",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {32u, "area032", "Yraall Road", Flag(AreaFeatureFlags::Dungeon), {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {33u,
     "area033",
     "Momo's Tower Entrance",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {34u,
     "area034",
     "Momo's Tower Interior",
     Flag(AreaFeatureFlags::Interior),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {35u, "area035", "Coffee Shop", Flag(AreaFeatureFlags::Interior), {0, 24, 0, 24, kInteriorPitch, kDefaultYaw}},
}};

void DefaultOnEnter(AreaScriptContext& ctx) {
    ctx.triggered_events.push_back(kEventEnterPrefix | ctx.area_id);
    if (ctx.area_id < kAct1AreaCount) {
        AreaSharedApplyCameraRail(ctx, kAct1Descriptors[ctx.area_id].rail);
    }
}

void DefaultOnTick(AreaScriptContext& ctx) {
    ++ctx.frame_count;
    if (ctx.area_id >= kAct1AreaCount) {
        return;
    }
    const auto& desc = kAct1Descriptors[ctx.area_id];
    if ((desc.features & Flag(AreaFeatureFlags::HasCameraRails)) != 0u) {
        AreaSharedApplyCameraRail(ctx, desc.rail);
    }
    if ((desc.features & Flag(AreaFeatureFlags::HasWallTrail)) != 0u) {
        AreaSharedEmitWallTrail(ctx, ctx.player_cell_x, ctx.player_cell_y);
    }
    if ((desc.features & Flag(AreaFeatureFlags::HasFishing)) != 0u) {
        ctx.triggered_events.push_back(kEventFishingTick | (ctx.frame_count & kFrameByteMask));
    }
}

u8 Area024OnScript(AreaScriptContext& ctx, u8 script_index) {
    if (script_index == 1u) {
        AreaSharedTriggerCellPalette(ctx, kDaunaCharX, kDaunaCharY, kDaunaCharPal);
    }
    return AreaSharedDefaultScript(ctx, script_index);
}

} // namespace

void RegisterAct1AreaPrograms(ProgramRegistry<AreaProgram>& registry) {
    for (const auto& desc : kAct1Descriptors) {
        AreaProgram prog{};
        prog.area_id = desc.id;
        prog.name = desc.name;
        prog.display_name = desc.display_name;
        prog.features = desc.features;
        prog.default_rail = desc.rail;
        prog.on_enter = DefaultOnEnter;
        prog.on_tick = DefaultOnTick;
        prog.on_area_script = desc.id == kAreaIdDaunaMineWhelp ? Area024OnScript : AreaSharedDefaultScript;
        registry.Register(prog.area_id, prog.name, prog);
    }
}

} // namespace bof3::story
