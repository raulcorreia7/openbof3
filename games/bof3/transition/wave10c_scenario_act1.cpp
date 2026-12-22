#include <bof3/domain/scenario/bunyan_raid.hpp>
#include <bof3/domain/scenario/cedar_woods_house.hpp>
#include <bof3/domain/scenario/manor_courtyard.hpp>
#include <bof3/domain/scenario/manor_fights.hpp>
#include <bof3/domain/scenario/manor_infiltration.hpp>
#include <bof3/domain/scenario/mcneil_approach.hpp>
#include <bof3/domain/scenario/rooftop_confrontation.hpp>
#include <bof3/domain/scenario/wyndia_lower.hpp>

#include "wave10c_scenario_abi.hpp"

namespace {

using namespace bof3::wave10c_abi;

extern "C" {
bof3::i32 Camera_TurnZ(bof3::i32 target, bof3::i32 step);
bof3::i32 Camera_TurnX(bof3::i32 target, bof3::i32 step);
void Script_Select(bof3::i32 script_id);
void Scene_SeedLeadActor(bof3::i32 script_id);

extern bof3::u8 g_InoculationState[];
extern bof3::u8 g_MenuStep[];
extern bof3::u8 g_ShopScreenType;
extern bof3::u8 g_ShopStockParam;
extern bof3::u8 g_AreaSceneMode;
extern bof3::u8 g_SndVoiceTargetVolume[];
extern bof3::u8 g_SndVoiceVolume[];
extern bof3::u8 g_CharSlot[];
extern bof3::u8 g_PadStates[];
} // extern "C"

inline constexpr bof3::usize kInoculationFontParamOffset = 6u;
inline constexpr bof3::usize kMenuStepOffset = 0u;
inline constexpr bof3::usize kCharSlotRei = 4u;

void open_cedar_shop(void* /*u*/) noexcept {
    g_InoculationState[kInoculationFontParamOffset] = static_cast<bof3::u8>(static_cast<bof3::i8>(-2));
    g_ShopScreenType = 1u;
    write_at<bof3::u8>(g_SysThreads, kGameEntryStateOffset, bof3::domain::scenario::kGameModeShop);
    write_at<bof3::u8>(g_MenuStep, kMenuStepOffset, 0u);
    g_ShopStockParam = 0u;
}

void spawn_bunyan_typed(void* /*u*/, bof3::u8 type) noexcept {
    const bof3::u8 slot = Actor_FindFreeSpawned();
    if (slot == bof3::domain::scenario::kSlotNone) {
        return;
    }
    bof3::u8* actor = g_SpawnedActors + (static_cast<bof3::usize>(slot) * kSpawnedStride);
    write_at<bof3::u8>(actor, kSpawnedFlagsOffset, bof3::domain::scenario::kActorInUse);
    write_at<bof3::u8>(actor, kSpawnedTypeOffset, type);
}

} // namespace

extern "C" {

void Scene_RunManorFight(void) {
    run_with_host([](bof3::domain::scenario::Host& h) { bof3::domain::scenario::manor_fights::step_manor_fight(h); });
}

void Scene_RunGalleryFight(void) {
    const bof3::domain::scenario::manor_fights::GalleryOps ops{
        .camera_angle_y = [](void*) -> bof3::i16 { return read_at<bof3::i16>(g_AreaCamera, kCamAngleYOffset); },
    };
    run_with_host(
        [&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::manor_fights::step_gallery_fight(h, ops); });
}

void Scene_RunUpperFight(void) {
    run_with_host([](bof3::domain::scenario::Host& h) { bof3::domain::scenario::manor_fights::step_upper_fight(h); });
}

void Scene_ManorCutsceneRun(void) {
    run_with_host(
        [](bof3::domain::scenario::Host& h) { bof3::domain::scenario::manor_infiltration::step_manor_cutscene(h); });
}

void Scene_RunCourtyardRetreat(void) {
    run_with_host(
        [](bof3::domain::scenario::Host& h) { bof3::domain::scenario::manor_infiltration::step_courtyard_retreat(h); });
}

void Scene_RunGuardCapture(void) {
    run_with_host(
        [](bof3::domain::scenario::Host& h) { bof3::domain::scenario::manor_infiltration::step_guard_capture(h); });
}

void Scene_ManorRoofRun(void) {
    const bof3::domain::scenario::manor_infiltration::RoofOps ops{
        .member1_field_mode = [](void*) -> bof3::u8 {
            return read_at<bof3::u8>(g_Game, kMemberStride + kMemberFieldModeOffset);
        },
        .camera_turn_z = [](void*, bof3::i32 t, bof3::i32 s) -> bof3::i32 { return Camera_TurnZ(t, s); },
    };
    run_with_host(
        [&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::manor_infiltration::step_manor_roof(h, ops); });
}

void Scene_RunManorApproach(void) {
    run_with_host(
        [](bof3::domain::scenario::Host& h) { bof3::domain::scenario::manor_courtyard::step_manor_approach(h); });
}

void Scene_ModeIdleSlot3__emi_scenario_scena02_00(void) {}

void Scene_RunWallInfiltration(void) {
    run_with_host(
        [](bof3::domain::scenario::Host& h) { bof3::domain::scenario::manor_courtyard::step_wall_infiltration(h); });
}

void Scene_ShowManorBoundary(void) {
    run_with_host(
        [](bof3::domain::scenario::Host& h) { bof3::domain::scenario::manor_courtyard::show_boundary_warning(h); });
}

void Scene_CedarWoodsHouseRun(void) {
    const bof3::domain::scenario::cedar_woods_house::ShopOps ops{.open_shop = &open_cedar_shop};
    run_with_host([&](bof3::domain::scenario::Host& h) {
        bof3::domain::scenario::cedar_woods_house::step_cedar_woods_house(h, ops);
    });
}

void Scene_RooftopConfrontationRun(void) {
    const bof3::domain::scenario::rooftop_confrontation::RooftopOps ops{
        .lead_tile_x = [](void*) -> bof3::i32 {
            return bof3::domain::scenario::coord_int(read_at<bof3::i32>(g_Game, kMemberPosXOffset));
        },
        .lead_tile_y = [](void*) -> bof3::i32 {
            return bof3::domain::scenario::coord_int(read_at<bof3::i32>(g_Game, kMemberPosYOffset));
        },
        .init_voice23 =
            [](void*) {
                g_SndVoiceTargetVolume[23] = 0x7Fu;
                g_SndVoiceVolume[23] = 0u;
            },
        .set_scene_mode = [](void*, bof3::u8 m) { g_AreaSceneMode = m; },
        .camera_turn_x = [](void*, bof3::i32 t, bof3::i32 s) -> bof3::i32 { return Camera_TurnX(t, s); },
    };
    run_with_host([&](bof3::domain::scenario::Host& h) {
        bof3::domain::scenario::rooftop_confrontation::step_rooftop_confrontation(h, ops);
    });
}

void Scene_RunBunyanRaid(void) {
    const bof3::domain::scenario::bunyan_raid::RaidOps ops{
        .chest_flag_4 = [](void*) -> bof3::u8 {
            return static_cast<bof3::u8>(SYS_TestFlag(g_SaveData + kSaveChestFlagsOffset, 4u));
        },
        .clear_rei_joined =
            [](void*) {
                const bof3::usize slot = g_CharSlot[kCharSlotRei];
                const bof3::usize off = kSaveCharsOffset + (slot * kSaveCharStride) + kSaveCharPartyFlagsOffset;
                g_SaveData[off] = static_cast<bof3::u8>(g_SaveData[off] & static_cast<bof3::u8>(~0x01u));
            },
        .spawn_typed = &spawn_bunyan_typed,
        .set_member_flag =
            [](void*, bof3::usize m, bof3::u8 mask) {
                const bof3::usize off = (m * kMemberStride) + kMemberFieldFlagsOffset;
                g_Game[off] = static_cast<bof3::u8>(g_Game[off] | mask);
            },
        .clear_member_flag =
            [](void*, bof3::usize m, bof3::u8 mask) {
                const bof3::usize off = (m * kMemberStride) + kMemberFieldFlagsOffset;
                g_Game[off] = static_cast<bof3::u8>(g_Game[off] & static_cast<bof3::u8>(~mask));
            },
        .pad_pressed = [](void*) -> bof3::u16 { return read_at<bof3::u16>(g_PadStates, 4u); },
        .select_script = [](void*, bof3::i32 s) { Script_Select(s); },
        .member0_script_pc = [](void*) -> bof3::u16 { return read_at<bof3::u16>(g_Game, kMemberScriptPcOffset); },
        .member0_anim_delay = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_Game, kMemberAnimDelayOffset); },
        .camera_moving = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_AreaCameraMotion, kCamMotMovingOffset); },
    };
    run_with_host(
        [&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::bunyan_raid::step_bunyan_raid(h, ops); });
}

void Scene_ModeIdleSlot7__emi_scenario_scena01_00(void) {}

void Scene_McneilRun(void) {
    const bof3::domain::scenario::mcneil_approach::McneilOps ops{
        .step_camera_offset_z =
            [](void*, bof3::i16 delta, bof3::i16 reset_value, bool reset) {
                write_at<bof3::u8>(g_AreaCameraMotion, kCamMotRefreshOffset, 2u);
                if (reset) {
                    write_at<bof3::i16>(g_AreaCameraMotion, kCamMotOffsetZOffset, reset_value);
                } else {
                    const bof3::i16 cur = read_at<bof3::i16>(g_AreaCameraMotion, kCamMotOffsetZOffset);
                    write_at<bof3::i16>(g_AreaCameraMotion, kCamMotOffsetZOffset, static_cast<bof3::i16>(cur + delta));
                }
            },
        .seed_lead_actor = [](void*, bof3::i32 s) { Scene_SeedLeadActor(s); },
    };
    run_with_host(
        [&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::mcneil_approach::step_mcneil(h, ops); });
}

void Scene_WyndiaLowerRun(void) {
    run_with_host([](bof3::domain::scenario::Host& h) { bof3::domain::scenario::wyndia_lower::step_wyndia_lower(h); });
}

} // extern "C"
