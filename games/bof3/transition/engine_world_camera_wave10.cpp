#include <bof3/domain/area/height_table.hpp>

#include "session_collision.h"
#include "session_orbit.h"
#include "session_play_clock.h"
#include "session_world.h"

#include <cstring>

namespace {

using namespace bof3::domain;
using namespace bof3::domain::area;

constexpr bof3::usize kWorldMapRegionCount = 11u;
constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kScratchpadSelfOffset = 0x48u;
constexpr bof3::u32 kAreaMapBundleAddr = 0x80104000u;
constexpr bof3::u32 kAreaMapCellsAddr = 0x80104030u;
constexpr bof3::usize kSavePlayClockOffset = 0x6E8u;
constexpr bof3::usize kSaveCelerityOffset = 0xC7Cu;
constexpr bof3::usize kSaveBonebreakOffset = 0xC80u;
constexpr bof3::usize kGameCurrentOffset = 0x3F0u;
constexpr bof3::usize kGameIndicatorOffset = 0x410u;
constexpr bof3::usize kGameIndicatorParamOffset = 0x41Bu;
constexpr bof3::usize kMemberStatusFieldFlagsOffset = 0x13Cu;
constexpr bof3::i32 kCameraTurnUnits = 4096;
constexpr bof3::i32 kCameraStepUnits = 22;
constexpr bof3::i32 kCameraRestPitch = -682;
constexpr bof3::i32 kCameraUpperPitch = -455;
constexpr bof3::i32 kCameraLowerYaw = 170;
constexpr bof3::i32 kCameraRestYaw = 512;
constexpr bof3::i32 kCameraUpperYaw = 853;
constexpr bof3::u8 kGameRequestSceneCamera = 9u;
constexpr bof3::u32 kPlayClockMaxHours = 99u;
constexpr bof3::usize kThreadGameModeOffset = 0x60u;
constexpr bof3::usize kThreadGameSubstateOffset = 0x62u;
constexpr bof3::usize kThreadGameRequestOffset = 0x80u;
constexpr bof3::usize kThreadCameraFromLeftOffset = 0x81u;
constexpr bof3::u16 kGameModeField = 2u;
constexpr bof3::u16 kGameSceneStepRun = 0u;
constexpr bof3::u16 kGameSceneStepOrbit = 1u;
constexpr bof3::u16 kGameSceneStepEnd = 2u;
constexpr bof3::usize kPadHeldOffset = 0u;
constexpr bof3::u16 kPadUpMask = 0x1000u;
constexpr bof3::u16 kPadRightMask = 0x2000u;
constexpr bof3::u16 kPadDownMask = 0x4000u;
constexpr bof3::u16 kPadLeftMask = 0x8000u;
constexpr bof3::usize kInputSlotView = 3u;
constexpr bof3::usize kCameraYawOffset = 4u;
constexpr bof3::u16 kAreaTidalCavesId = 0x68u;

using Callback = void (*)(void);

struct WorldMapRegion {
    Callback walk;
    Callback entry;
    Callback flock;
    Callback script;
    Callback clouds;
    void* map_points;
    bof3::u8 area_id;
    bof3::u8 pad[7];
};

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void* Port_HookTableBase(const char* name, void* default_base);
void Area_SceneDispatch(void);
void Game_RunSceneFrame(void);
void func_801F53D4__emi_etc_game_00(void);
void func_801F5918__emi_etc_game_00(void);
bof3::u8 WorldMap_FindRegion(void);

extern bof3::u8 g_PadStates[];
extern bof3::u16 g_InputMasks[];
extern bof3::u8 g_SysThreads[];
extern bof3::u8 g_AreaCamera[];
extern bof3::u8 g_CameraOrbitAngle[];
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_Game[];
extern bof3::u8 g_GameArea[];
extern bof3::u8 g_AreaHeightOffsetEnabled;
extern const WorldMapRegion g_WorldMapRegions[];
extern const Callback g_WorldMapGuides[];
} // extern "C"

bof3::u8* host_ptr_u8(bof3::u32 addr) {
    return static_cast<bof3::u8*>(psx_host_ptr(addr));
}

bof3::u8* get_scratch() noexcept {
    return host_ptr_u8(kScratchpadBaseAddr);
}

bof3::u8* get_self() noexcept {
    bof3::u8* self = nullptr;
    std::memcpy(static_cast<void*>(&self), static_cast<const void*>(get_scratch() + kScratchpadSelfOffset),
                sizeof(self));
    return self;
}

bof3::i16 terrain_height_at(bof3::i32 x, bof3::i32 y, bof3::u8 mode, bof3::u8* step) {
    const auto* bundle = host_ptr_u8(kAreaMapBundleAddr);
    const auto* cells = reinterpret_cast<const signed char*>(host_ptr_u8(kAreaMapCellsAddr));
    const auto height_off = static_cast<bof3::usize>(read_at<bof3::u16>(bundle, kBundleHeightOffsetField)) *
                            static_cast<bof3::usize>(kBundleSectionWordBytes);
    const auto* lifts = reinterpret_cast<const signed char*>(bundle + height_off);
    return session_terrain_height(x, y, bundle[0], bundle[1], cells, lifts, g_AreaHeightOffsetEnabled, mode, step);
}

const WorldMapRegion* current_world_region() {
    const bof3::u32 index = WorldMap_FindRegion();
    return index < kWorldMapRegionCount ? &g_WorldMapRegions[index] : nullptr;
}

void camera_orbit_step(bof3::i32 easing) {
    const auto held = read_at<bof3::u16>(g_PadStates, kPadHeldOffset);
    const OrbitInput input{
        read_at<bof3::i16>(g_AreaCamera, 0u),
        read_at<bof3::i16>(g_AreaCamera, kCameraYawOffset),
        g_SysThreads[kThreadCameraFromLeftOffset],
        easing,
        static_cast<bof3::i32>(held & g_InputMasks[kInputSlotView]),
        static_cast<bof3::i32>(held & kPadDownMask),
        static_cast<bof3::i32>(held & kPadUpMask),
        static_cast<bof3::i32>(held & kPadRightMask),
        static_cast<bof3::i32>(held & kPadLeftMask),
        kCameraTurnUnits,
        kCameraStepUnits,
        kCameraRestPitch,
        kCameraUpperPitch,
        kCameraLowerYaw,
        kCameraRestYaw,
        kCameraUpperYaw,
    };
    const OrbitUpdate step = session_orbit(input);
    write_at<bof3::i16>(g_AreaCamera, 0u, static_cast<bof3::i16>(step.pitch));
    write_at<bof3::i16>(g_AreaCamera, kCameraYawOffset, static_cast<bof3::i16>(step.yaw));
    const auto ox = step.reset_pitch != 0
                        ? static_cast<bof3::i16>(step.pitch)
                        : static_cast<bof3::i16>(read_at<bof3::i16>(g_CameraOrbitAngle, 0u) + step.pitch - input.pitch);
    const auto oz =
        step.reset_yaw != 0
            ? static_cast<bof3::u16>(step.yaw)
            : static_cast<bof3::u16>(read_at<bof3::u16>(g_CameraOrbitAngle, kCameraYawOffset) + step.yaw - input.yaw);
    write_at<bof3::i16>(g_CameraOrbitAngle, 0u, ox);
    write_at<bof3::u16>(g_CameraOrbitAngle, kCameraYawOffset, oz);
    if (step.released != 0) {
        g_SysThreads[kThreadCameraFromLeftOffset] = static_cast<bof3::u8>(step.from_left);
        write_at<bof3::u16>(g_SysThreads, kThreadGameSubstateOffset,
                            static_cast<bof3::u16>(read_at<bof3::u16>(g_SysThreads, kThreadGameSubstateOffset) + 1u));
    }
}

SessionPlayClockTime read_clock(bof3::usize o) {
    return {g_SaveData[o], g_SaveData[o + 1u], g_SaveData[o + 2u], g_SaveData[o + 3u]};
}

void write_clock(bof3::usize offset, const SessionPlayClockTime& t) {
    g_SaveData[offset] = t.hours;
    g_SaveData[offset + 1u] = t.minutes;
    g_SaveData[offset + 2u] = t.seconds;
    g_SaveData[offset + 3u] = t.thirtieths;
}

} // namespace

extern "C" {

void Area_HeightSet(bof3::i32 x, bof3::i32 y, bof3::u8 value) {
    set_area_height(host_ptr_u8(kAreaMapBundleAddr), x, y, value);
}

bof3::i16 Area_HeightSample(bof3::i32 x, bof3::i32 y) {
    return terrain_height_at(x, y, 0u, nullptr);
}

bof3::i32 Area_HeightGet(bof3::i32 x, bof3::i32 y, bof3::u8 mode) {
    return terrain_height_at(x, y, mode, get_scratch());
}

void Area_HeightEnableOffset(void) {
    bof3::u8* current = nullptr;
    std::memcpy(static_cast<void*>(&current), static_cast<const void*>(g_Game + kGameCurrentOffset), sizeof(current));
    const bof3::u8 flags = (get_self() == g_Game + kGameIndicatorOffset) ? g_Game[kGameIndicatorParamOffset]
                                                                         : current[kMemberStatusFieldFlagsOffset];
    if ((flags & 1u) != 0u) g_AreaHeightOffsetEnabled = 1u;
}

bof3::i16 Area_HeightRead(bof3::i32 x, bof3::i32 y) {
    Area_HeightEnableOffset();
    const bof3::i16 height = Area_HeightSample(x, y);
    g_AreaHeightOffsetEnabled = 0u;
    return height;
}

bof3::i32 Area_HeightReadStep(bof3::i32 x, bof3::i32 y, bof3::u8 mode) {
    Area_HeightEnableOffset();
    const bof3::i32 height = Area_HeightGet(x, y, mode);
    g_AreaHeightOffsetEnabled = 0u;
    return height;
}

void WorldMap_DispatchTidalCaves(void) {
    if (read_at<bof3::u16>(g_GameArea, 0u) == kAreaTidalCavesId)
        func_801F53D4__emi_etc_game_00();
    else
        func_801F5918__emi_etc_game_00();
}

bof3::u8 WorldMap_FindRegion(void) {
    const auto area = read_at<bof3::u16>(g_GameArea, 0u);
    const auto* rows = static_cast<const WorldMapRegion*>(
        Port_HookTableBase("world_map_regions", const_cast<WorldMapRegion*>(g_WorldMapRegions)));
    unsigned ids[kWorldMapRegionCount]{};
    for (bof3::usize i = 0u; i < kWorldMapRegionCount; ++i) {
        ids[i] = rows[i].area_id;
    }
    return static_cast<bof3::u8>(session_map_region(ids, static_cast<unsigned>(kWorldMapRegionCount), area));
}

void* WorldMap_GetPoints(void) {
    const WorldMapRegion* region = current_world_region();
    return region != nullptr ? region->map_points : nullptr;
}

void WorldMap_StepWalk(void) {
    if (const auto* r = current_world_region(); r != nullptr && r->walk != nullptr) r->walk();
}

void WorldMap_StepEntry(void) {
    if (const auto* r = current_world_region(); r != nullptr && r->entry != nullptr) r->entry();
}

void WorldMap_StepFlock(void) {
    if (const auto* r = current_world_region(); r != nullptr && r->flock != nullptr) r->flock();
}

void WorldMap_StepScript(void) {
    if (const auto* r = current_world_region(); r != nullptr && r->script != nullptr) r->script();
}

void WorldMap_DrawClouds(void) {
    if (const auto* r = current_world_region(); r != nullptr && r->clouds != nullptr) r->clouds();
}

void WorldMap_UpdateLocationGuide(void) {
    const bof3::u32 index = WorldMap_FindRegion();
    if (index < kWorldMapRegionCount && g_WorldMapGuides[index] != nullptr) g_WorldMapGuides[index]();
}

void Game_CameraOrbitByPad(void) {
    camera_orbit_step(0);
}
void Game_EaseCameraToRest(void) {
    camera_orbit_step(1);
}

void Game_SceneCameraUpdate(void) {
    const auto phase = read_at<bof3::u16>(g_SysThreads, kThreadGameSubstateOffset);
    switch (phase) {
    case kGameSceneStepRun:
        Area_SceneDispatch();
        break;
    case kGameSceneStepOrbit:
        Game_CameraOrbitByPad();
        break;
    case kGameSceneStepEnd:
        Game_EaseCameraToRest();
        break;
    default:
        return;
    }
    Game_RunSceneFrame();
    if (phase == kGameSceneStepRun && g_SysThreads[kThreadGameRequestOffset] == 0u) {
        write_at<bof3::u16>(g_SysThreads, kThreadGameModeOffset, kGameModeField);
    }
    if (phase == kGameSceneStepEnd && read_at<bof3::i16>(g_AreaCamera, 0u) == kCameraRestPitch &&
        read_at<bof3::i16>(g_AreaCamera, kCameraYawOffset) == kCameraRestYaw) {
        write_at<bof3::u16>(g_SysThreads, kThreadGameSubstateOffset, kGameSceneStepRun);
    }
}

void Game_UpdateClock(void) {
    SessionPlayClockState state{
        read_clock(kSavePlayClockOffset),
        read_clock(kSaveCelerityOffset),
        read_clock(kSaveBonebreakOffset),
    };
    state = session_play_clock_update(state, g_SysThreads[kThreadGameRequestOffset] == kGameRequestSceneCamera ? 1 : 0,
                                      kPlayClockMaxHours);
    write_clock(kSavePlayClockOffset, state.play_clock);
    write_clock(kSaveCelerityOffset, state.celerity_timer);
    write_clock(kSaveBonebreakOffset, state.bonebreak_timer);
}

} // extern "C"
