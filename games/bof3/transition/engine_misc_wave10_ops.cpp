#include <bof3/domain/area/height_table.hpp>
#include <bof3/domain/cd/lz77_decoder.hpp>
#include <bof3/domain/emi/party_archive.hpp>

#include "session_collision.h"
#include "session_orbit.h"
#include "session_placement.h"
#include "session_play_clock.h"
#include "session_world.h"

#include <cstring>

namespace {

using namespace bof3::domain;
using namespace bof3::domain::area;
using namespace bof3::domain::cd;
using namespace bof3::domain::emi;

constexpr bof3::usize kWorldMapRegionCount = 11u;

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kScratchpadSelfOffset = 0x48u;
constexpr bof3::u32 kLz77ContextAddr = 0x800327A0u;
constexpr bof3::u32 kAreaMapBundleAddr = 0x80104000u;
constexpr bof3::u32 kAreaMapCellsAddr = 0x80104030u;
constexpr bof3::usize kSaveEmiLoadedOffset = 0x74Cu;
constexpr bof3::usize kSavePlayClockOffset = 0x6E8u;
constexpr bof3::usize kSaveCelerityOffset = 0xC7Cu;
constexpr bof3::usize kSaveBonebreakOffset = 0xC80u;
constexpr bof3::usize kGameCurrentOffset = 0x3F0u;
constexpr bof3::usize kGameWalkFlagsOffset = 0x3FEu;
constexpr bof3::usize kGameIndicatorOffset = 0x410u;
constexpr bof3::usize kGameIndicatorParamOffset = 0x41Bu;
constexpr bof3::usize kMemberStatusFieldFlagsOffset = 0x13Cu;
constexpr bof3::usize kMemberFacingOffset = 0x08u;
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
constexpr bof3::usize kActorHeightIntOffset = 0x3Eu;
constexpr bof3::u16 kAreaTidalCavesId = 0x68u;
constexpr bof3::u8 kActorAnimSkipState = 0x0Au;
constexpr bof3::u8 kActorScriptRunningFlag = 0x40u;
constexpr bof3::u8 kActorMoveModeNormal = 2u;
constexpr bof3::u8 kActorDirectionMask = 0x07u;
constexpr bof3::u8 kActorOppositeDirXor = 0x04u;
constexpr bof3::u16 kActorStepAsideThreshold = 0x1Fu;
constexpr bof3::u32 kHalfwordMask = 0xFFFFu;
constexpr bof3::usize kScratchpadStepFlagOffset = 0u;
constexpr bof3::usize kScratchpadInteractionFlagOffset = 3u;

using Callback = void (*)(void);
using ActorCallback = void (*)(bof3::u8*);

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
bof3::u32 psx_guest_addr(const void* ptr);
void* Port_HookTableBase(const char* name, void* default_base);
bof3::i32 session_repeat(bof3::u32 held, bof3::u32 pressed);
bof3::i32 session_steps(void);
void session_phase_set(bof3::i32 value);
bof3::u8 Area_CellGetCode(bof3::i16 cell_x, bof3::i16 cell_y);
bof3::u8 Area_CellTestCorners(bof3::i32 x, bof3::i32 y, bof3::i32 flag, bof3::i32 code, bof3::u8 mask);
bof3::i32 Actor_FindInRange(bof3::i32 x, bof3::i32 y, bof3::i32 mode);
void Area_SceneDispatch(void);
void Game_RunSceneFrame(void);
void func_801F53D4__emi_etc_game_00(void);
void func_801F5918__emi_etc_game_00(void);
bof3::u8 Actor_StartMessage(bof3::u8* state);
void Actor_EndInteraction(bof3::u8* actor);
void Game_RunAreaAction(void);
void Actor_TryStepAside(bof3::u8* actor);
void Script_DispatchSelector(bof3::u8 dir);
void Script_AnimStepLoop(void);
void Script_AnimStepOnce(void);
void EMI_ArchiveLoad(bof3::u32 emi_id);
bof3::i32 EMI_IsReady(void);
void SYS_ThreadWait(bof3::u32 ticks);
void SYS_ShowFileNotFound(void);
bof3::u8 WorldMap_FindRegion(void);
bof3::i16 Area_HeightRead(bof3::i32 x, bof3::i32 y);
bof3::i32 Area_HeightReadStep(bof3::i32 x, bof3::i32 y, bof3::u8 mode);

// Callback references for read-only SLUS handler tables.
void CD_Idle(void);
void CD_SetSpeed(void);
void CD_Seek(void);
void CD_OnSeek(void);
void CD_Read(void);
void CD_OnRead(void);
void CD_Pause(void);
void CD_OnPause(void);
void EMI_SectorIdle(void);
void EMI_SectorCopyToScratchpad(void);
void EMI_SectorDecompress(void);
void EMI_SectorUploadImage(void);
void EMI_VABUploadBody(void);
void EMI_DoNothing(void);
void GFX_FadeToBlack(void);
void GFX_FadeFromBlack(void);
void GFX_FadeToBlackFast(void);
void GFX_FadeFromBlackFast(void);
void GFX_FadeToBlackSlow(void);
void GFX_FadeFromBlackSlow(void);
void GFX_FadeToBlackFront(void);
void GFX_FadeFromBlackFront(void);
void GFX_FadeToWhite(void);
void GFX_FadeFromWhite(void);
void GFX_ZoomToBlackSlow(void);
void GFX_ZoomFromBlackSlow(void);
void GFX_StartBlackFade(void);
void GFX_FadeToBlackSlower(void);
void GFX_FadeFromBlackSlower(void);
void GFX_FadeToWhiteSlower(void);
void GFX_FadeFromWhiteSlower(void);
void GFX_ZoomToBlackSlower(void);
void GFX_FadeCameraZoomOut(void);
void GFX_FadeToBlackSlowest(void);
void GFX_SpinToBlack(void);

extern bof3::u8 g_PadStates[];
extern bof3::u16 g_InputMasks[];
extern bof3::u8 g_SysThreads[];
extern bof3::u8 g_AreaCamera[];
extern bof3::u8 g_CameraOrbitAngle[];
extern bof3::u8 g_SaveData[];
extern bof3::u8 g_Game[];
extern bof3::u8 g_GameArea[];
extern bof3::u8 g_Actors[];
extern bof3::u8* g_CurrentActor;
extern const ActorCallback g_ActorModeHandlers[];
extern bof3::u8 g_AreaHeightOffsetEnabled;
extern const WorldMapRegion g_WorldMapRegions[];
extern const Callback g_WorldMapGuides[];
extern const bof3::u8 g_PartyArchiveMembers[];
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

void set_self(bof3::u8* ptr) noexcept {
    std::memcpy(static_cast<void*>(get_scratch() + kScratchpadSelfOffset), static_cast<const void*>(&ptr), sizeof(ptr));
}

Lz77Ops lz77_ops() noexcept {
    return Lz77Ops{.host_ptr = &host_ptr_u8, .guest_addr = &psx_guest_addr};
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

SessionPlayClockTime read_clock(bof3::usize offset) {
    return SessionPlayClockTime{
        g_SaveData[offset],
        g_SaveData[offset + 1u],
        g_SaveData[offset + 2u],
        g_SaveData[offset + 3u],
    };
}

void write_clock(bof3::usize offset, const SessionPlayClockTime& t) {
    g_SaveData[offset] = t.hours;
    g_SaveData[offset + 1u] = t.minutes;
    g_SaveData[offset + 2u] = t.seconds;
    g_SaveData[offset + 3u] = t.thirtieths;
}

bof3::i32 placement_cell_code(void*, bof3::i32 x, bof3::i32 y) {
    return Area_CellGetCode(static_cast<bof3::i16>(x), static_cast<bof3::i16>(y));
}

bof3::i32 placement_cell_test_corners(void*, bof3::i32 x, bof3::i32 y, bof3::i32 flag, bof3::i32 code, bof3::u8 mask) {
    return Area_CellTestCorners(x, y, flag, code, mask);
}

bof3::i32 placement_height_read(void*, bof3::i32 x, bof3::i32 y) {
    return Area_HeightRead(x, y);
}

PlacementHeightStep placement_height_step(void*, bof3::i32 x, bof3::i32 y, bof3::u32 dir) {
    return PlacementHeightStep{
        Area_HeightReadStep(x, y, static_cast<bof3::u8>(dir)),
        get_scratch()[kScratchpadStepFlagOffset] != 0u ? 1 : 0,
    };
}

bof3::i32 placement_find_actor(void*, bof3::i32 x, bof3::i32 y, bof3::i32 mode) {
    return Actor_FindInRange(x, y, mode);
}

bof3::i32 placement_actor_height(void*) {
    return read_at<bof3::i16>(get_self(), kActorHeightIntOffset);
}

void placement_set_actor_height(void*, bof3::i32 height) {
    write_at<bof3::i16>(get_self(), kActorHeightIntOffset, static_cast<bof3::i16>(height));
}

bof3::i32 placement_field_flags(void*) {
    bof3::u8* current = nullptr;
    std::memcpy(static_cast<void*>(&current), static_cast<const void*>(g_Game + kGameCurrentOffset), sizeof(current));
    return current[kMemberStatusFieldFlagsOffset];
}

void step_actor_animation(bof3::u8* actor) {
    bof3::u8* const self = get_self();
    if (self[kActorVars3Offset] == kActorAnimSkipState) {
        return;
    }
    const bof3::u8 flags = actor[kActorInteractionFlagsOffset];
    if ((flags & kActorScriptRunningFlag) == 0u) {
        if ((flags & kActorIntMoving) != 0u) {
            Script_DispatchSelector(self[kActorDirectionOffset]);
            actor[kActorInteractionFlagsOffset] = static_cast<bof3::u8>(flags & ~kActorIntMoving);
        } else if ((self[kActorOptionFlagsOffset] & kActorOptWaitStream) == 0u) {
            const bof3::i32 extra = actor[kActorMoveModeOffset] < kActorMoveModeNormal
                                        ? 0
                                        : static_cast<bof3::i32>(actor[kActorMoveModeOffset]) - kActorMoveModeNormal;
            for (bof3::i32 j = 0; j <= extra; ++j) {
                Script_AnimStepLoop();
            }
        }
    } else if ((self[kActorOptionFlagsOffset] & kActorOptWaitStream) == 0u) {
        if ((self[kActorFlagsOffset] & kActorFlagStepMove) != 0u) {
            Script_AnimStepLoop();
        } else {
            Script_AnimStepOnce();
        }
    }
}

bof3::u8 find_party_archive_slot(bof3::u8 a, bof3::u8 b, bof3::u8 c) {
    return find_party_archive(a, b, c, g_SaveData[kSaveEmiLoadedOffset], g_PartyArchiveMembers, get_scratch(),
                              &SYS_ShowFileNotFound);
}

} // namespace

extern "C" {

extern const Callback g_CDStateHandlers[9] = {
    &CD_Idle, &CD_SetSpeed, &CD_Seek, &CD_OnSeek, &CD_Read, &CD_OnRead, &CD_Pause, &CD_OnPause, &CD_Idle,
};
extern const bof3::uptr g_EmiRingSteps[6] = {
    reinterpret_cast<bof3::uptr>(&EMI_SectorIdle),       reinterpret_cast<bof3::uptr>(&EMI_SectorCopyToScratchpad),
    reinterpret_cast<bof3::uptr>(&EMI_SectorDecompress), reinterpret_cast<bof3::uptr>(&EMI_SectorUploadImage),
    reinterpret_cast<bof3::uptr>(&EMI_VABUploadBody),    reinterpret_cast<bof3::uptr>(&EMI_DoNothing),
};
extern const bof3::u8 g_UIIconClutColumns[24] = {
    0x08u, 0x09u, 0x08u, 0x09u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x09u, 0x09u, 0x09u,
    0x08u, 0x08u, 0x09u, 0x09u, 0x08u, 0x09u, 0x09u, 0x09u, 0x09u, 0x00u, 0x00u, 0x00u,
};

extern const char g_SysMissingFileText[16] = "FILE NOT FOUND";
extern const char g_SysFileIdFormat[20] = "ID %02X/%02X/%02X";
extern const bof3::u32 g_SysRamSizes[4] = {0x00200000u, 0x00200000u, 0x00200000u, 0x00200000u};
extern const bof3::i32 g_SysZeroVector[4] = {0, 0, 0, 0};

extern const Callback g_UIModeLocals[21] = {
    &GFX_FadeToBlack,         &GFX_FadeFromBlack,     &GFX_FadeToBlackFast,     &GFX_FadeFromBlackFast,
    &GFX_FadeToBlackSlow,     &GFX_FadeFromBlackSlow, &GFX_FadeToBlackFront,    &GFX_FadeFromBlackFront,
    &GFX_FadeToWhite,         &GFX_FadeFromWhite,     &GFX_ZoomToBlackSlow,     &GFX_ZoomFromBlackSlow,
    &GFX_StartBlackFade,      &GFX_FadeToBlackSlower, &GFX_FadeFromBlackSlower, &GFX_FadeToWhiteSlower,
    &GFX_FadeFromWhiteSlower, &GFX_ZoomToBlackSlower, &GFX_FadeCameraZoomOut,   &GFX_FadeToBlackSlowest,
    &GFX_SpinToBlack,
};

extern const char g_LogoExePath[20] = "\\LOGO\\LOGO.EXE;1\0\0\0";
extern const char g_ExceptionStrings[0x17C] = "EXCEPTION\0\0\0"
                                              "CAUS\0\0\0\0"
                                              "SR\0\0"
                                              "MDLO\0\0\0\0"
                                              "MDHI\0\0\0\0"
                                              "EPC\0"
                                              "RA\0\0"
                                              "FP\0\0"
                                              "SP\0\0"
                                              "GP\0\0"
                                              "K1\0\0"
                                              "K0\0\0"
                                              "T9\0\0"
                                              "T8\0\0"
                                              "S7\0\0"
                                              "S6\0\0"
                                              "S5\0\0"
                                              "S4\0\0"
                                              "S3\0\0"
                                              "S2\0\0"
                                              "S1\0\0"
                                              "S0\0\0"
                                              "T7\0\0"
                                              "T6\0\0"
                                              "T5\0\0"
                                              "T4\0\0"
                                              "T3\0\0"
                                              "T2\0\0"
                                              "T1\0\0"
                                              "T0\0\0"
                                              "A3\0\0"
                                              "A2\0\0"
                                              "A1\0\0"
                                              "A0\0\0"
                                              "V1\0\0"
                                              "V0\0\0"
                                              "AT\0\0"
                                              "ZERO\0\0\0\0"
                                              "ARITHMETIC OVERFLOW\0"
                                              "COPROCESSOR UNSABLE\0"
                                              "RESERVED INSTRUCTION\0\0\0\0"
                                              "BREAK INSTRUCTION\0\0\0"
                                              "SYSCALL\0"
                                              "BUS ERROR ON DATA\0\0\0"
                                              "BUS ERROR ON INSTRUCTION\0\0\0\0"
                                              "ADDRESS ERROR ON STORE\0\0"
                                              "ADDRESS ERROR ON LOAD\0\0\0"
                                              "\0\0\0\0"
                                              "INTERRRUPT\0";
extern const char g_ExceptionHexFormat[8] = "%08X\0\0\0";

extern const char g_SlusBuildStamp[36] = "CAPCOMMar 26 199809:43:00CAPCOM0000";
extern const void* const g_ExceptionNames[37] = {
    g_ExceptionStrings + 0xA8, g_ExceptionStrings + 0xA4, g_ExceptionStrings + 0xA0, g_ExceptionStrings + 0x9C,
    g_ExceptionStrings + 0x98, g_ExceptionStrings + 0x94, g_ExceptionStrings + 0x90, g_ExceptionStrings + 0x8C,
    g_ExceptionStrings + 0x88, g_ExceptionStrings + 0x84, g_ExceptionStrings + 0x80, g_ExceptionStrings + 0x7C,
    g_ExceptionStrings + 0x78, g_ExceptionStrings + 0x74, g_ExceptionStrings + 0x70, g_ExceptionStrings + 0x6C,
    g_ExceptionStrings + 0x68, g_ExceptionStrings + 0x64, g_ExceptionStrings + 0x60, g_ExceptionStrings + 0x5C,
    g_ExceptionStrings + 0x58, g_ExceptionStrings + 0x54, g_ExceptionStrings + 0x50, g_ExceptionStrings + 0x4C,
    g_ExceptionStrings + 0x48, g_ExceptionStrings + 0x44, g_ExceptionStrings + 0x40, g_ExceptionStrings + 0x3C,
    g_ExceptionStrings + 0x38, g_ExceptionStrings + 0x34, g_ExceptionStrings + 0x30, g_ExceptionStrings + 0x2C,
    g_ExceptionStrings + 0x28, g_ExceptionStrings + 0x20, g_ExceptionStrings + 0x18, g_ExceptionStrings + 0x14,
    g_ExceptionStrings + 0x0C,
};
extern const void* const g_ExceptionTitle = g_ExceptionStrings;
extern const void* const g_ExceptionCauseNames[13] = {
    g_ExceptionStrings + 0x170, g_ExceptionStrings + 0x16C, g_ExceptionStrings + 0x16C, g_ExceptionStrings + 0x16C,
    g_ExceptionStrings + 0x154, g_ExceptionStrings + 0x13C, g_ExceptionStrings + 0x120, g_ExceptionStrings + 0x10C,
    g_ExceptionStrings + 0x104, g_ExceptionStrings + 0x0F0, g_ExceptionStrings + 0x0D8, g_ExceptionStrings + 0x0C4,
    g_ExceptionStrings + 0x0B0,
};

bof3::i32 INPUT_GetRepeatedButtons(bof3::i32 button_mask) {
    return session_repeat(read_at<bof3::u16>(g_PadStates, kPadHeldOffset),
                          static_cast<bof3::u32>(button_mask) & kHalfwordMask);
}

bof3::u8* LZ77_CopyBytes(bof3::u8* dest, const bof3::u8* src, bof3::u32 count) {
    return lz77_copy_bytes(dest, src, count);
}

void LZ77_DecodeBegin(bof3::u8* dest) {
    lz77_decode_begin(lz77_ops(), host_ptr_u8(kLz77ContextAddr), dest);
}

bof3::i32 LZ77_DecodeStep(void) {
    return lz77_decode_step(lz77_ops(), host_ptr_u8(kLz77ContextAddr));
}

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
    if ((flags & 1u) != 0u) {
        g_AreaHeightOffsetEnabled = 1u;
    }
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
    if (read_at<bof3::u16>(g_GameArea, 0u) == kAreaTidalCavesId) {
        func_801F53D4__emi_etc_game_00();
    } else {
        func_801F5918__emi_etc_game_00();
    }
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
    const WorldMapRegion* region = current_world_region();
    if (region != nullptr && region->walk != nullptr) {
        region->walk();
    }
}

void WorldMap_StepEntry(void) {
    const WorldMapRegion* region = current_world_region();
    if (region != nullptr && region->entry != nullptr) {
        region->entry();
    }
}

void WorldMap_StepFlock(void) {
    const WorldMapRegion* region = current_world_region();
    if (region != nullptr && region->flock != nullptr) {
        region->flock();
    }
}

void WorldMap_StepScript(void) {
    const WorldMapRegion* region = current_world_region();
    if (region != nullptr && region->script != nullptr) {
        region->script();
    }
}

void WorldMap_DrawClouds(void) {
    const WorldMapRegion* region = current_world_region();
    if (region != nullptr && region->clouds != nullptr) {
        region->clouds();
    }
}

void WorldMap_UpdateLocationGuide(void) {
    const bof3::u32 index = WorldMap_FindRegion();
    if (index < kWorldMapRegionCount && g_WorldMapGuides[index] != nullptr) {
        g_WorldMapGuides[index]();
    }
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

bof3::u8 Game_TestMapCells(bof3::i32 pos_x, bof3::i32 pos_y, bof3::i32 flag, bof3::i32 wanted_code,
                           bof3::u8 mask_cells) {
    const PlacementMapCells query{
        pos_x, pos_y, flag, wanted_code, mask_cells, nullptr, &placement_cell_code,
    };
    return session_placement_map_cells(&query);
}

bof3::i32 Game_TestPlacement(bof3::i32 pos_x, bof3::i32 pos_y, bof3::i32 probe_flag, bof3::i16 probe_range) {
    const PlacementProbe probe{
        pos_x,
        pos_y,
        probe_flag,
        probe_range,
        nullptr,
        &placement_cell_test_corners,
        &placement_height_read,
        &placement_height_step,
        &placement_find_actor,
        &placement_actor_height,
        &placement_set_actor_height,
        &placement_field_flags,
    };
    return session_test_placement(&probe);
}

bof3::i32 Actor_RunInteractions(void) {
    const bof3::i32 busy = read_at<bof3::u16>(g_Game, kGameWalkFlagsOffset) & kWalkLeaderSwitchActive;
    if (busy != 0) {
        return busy;
    }
    for (bof3::usize i = 0u; i < kEntityMax; ++i) {
        bof3::u8* const actor = g_Actors + i * kActorStride;
        set_self(actor);
        g_CurrentActor = actor;
        if ((actor[kActorFlagsOffset] & kActorFlagInUse) == 0u) {
            continue;
        }
        get_scratch()[kScratchpadInteractionFlagOffset] = 0u;
        const bof3::u8 iflags = actor[kActorInteractionFlagsOffset];
        if (actor[kActorTimerOffset] == 0u && (iflags & kActorIntScriptPending) != 0u) {
            if ((iflags & kActorIntScriptRequest) != 0u) {
                if (static_cast<bof3::i8>(Actor_StartMessage(actor + kActorInteractionFlagsOffset)) != 0 &&
                    (actor[kActorOptionFlagsOffset] & kActorOptRouteLocked) == 0u) {
                    bof3::u8* const self = get_self();
                    actor[kActorTargetDirOffset] =
                        static_cast<bof3::u8>(self[kActorDirectionOffset] & kActorDirectionMask);
                    if ((self[kActorOptionFlagsOffset] & kActorOptKeepFacing) == 0u) {
                        self[kActorDirectionOffset] = static_cast<bof3::u8>(
                            (g_Game[kMemberFacingOffset] ^ kActorOppositeDirXor) & kActorDirectionMask);
                    }
                    Script_DispatchSelector(static_cast<bof3::u8>(self[kActorDirectionOffset] & kActorDirectionMask));
                    if (self[kActorModeOffset] == kActorModeTurn) {
                        actor[kActorTargetDirOffset] = static_cast<bof3::u8>(actor[kActorTargetDirOffset] | 1u);
                    }
                }
            } else {
                Actor_EndInteraction(actor);
            }
        } else if ((g_CurrentActor[kActorInteractionFlagsOffset] & kActorIntPending) != 0u) {
            Game_RunAreaAction();
            continue;
        } else if (read_at<bof3::u16>(actor, kActorRoll90Offset) >= kActorStepAsideThreshold &&
                   get_self()[kActorTimerOffset] == 0u) {
            Actor_TryStepAside(actor);
        } else {
            g_ActorModeHandlers[get_self()[kActorModeOffset]](actor);
        }
        step_actor_animation(actor);
    }
    const bof3::i32 result = session_steps();
    session_phase_set(result);
    return result;
}

void EMI_ArchiveLoadFamily(bof3::u8 index, bof3::u8 family) {
    load_emi_family(index, family, g_SaveData + kSaveEmiLoadedOffset, &EMI_ArchiveLoad);
}

void EMI_PartyLoadCode(bof3::u8 member_a, bof3::u8 member_b, bof3::u8 member_c) {
    const bof3::u8 slot = find_party_archive_slot(member_a, member_b, member_c);
    if ((g_SaveData[kSaveEmiLoadedOffset] & kEmiLoadedMask) != slot) {
        EMI_ArchiveLoadFamily(slot, kEmiFamilyPlp);
    }
}

void EMI_PartyLoad(bof3::u8 member_a, bof3::u8 member_b, bof3::u8 member_c, bof3::u8 family) {
    const bof3::u8 slot = find_party_archive_slot(member_a, member_b, member_c);
    const bof3::u8 hint = g_SaveData[kSaveEmiLoadedOffset];
    if (family != 0u) {
        if (hint == slot) {
            return;
        }
    } else if (hint == static_cast<bof3::u8>(slot | kEmiLoadedPlBit)) {
        return;
    }
    EMI_ArchiveLoadFamily(slot, family);
}

void EMI_PartyLoadArchives(bof3::u8 member_a, bof3::u8 member_b, bof3::u8 member_c, bof3::u8 family) {
    if (family == 0u) {
        EMI_PartyLoadCode(member_a, member_b, member_c);
        while (EMI_IsReady() == 0) {
            SYS_ThreadWait(1u);
        }
    }
    EMI_PartyLoad(member_a, member_b, member_c, family);
    while (EMI_IsReady() == 0) {
        SYS_ThreadWait(1u);
    }
}

} // extern "C"
