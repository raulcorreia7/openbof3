#include <bof3/domain/scenario/desert_lift.hpp>
#include <bof3/domain/scenario/dragnier_surface.hpp>
#include <bof3/domain/scenario/mine_dragon.hpp>
#include <bof3/domain/scenario/momo_tower.hpp>
#include <bof3/domain/scenario/ogre_road.hpp>
#include <bof3/domain/scenario/parch_shisu.hpp>
#include <bof3/domain/scenario/shisu_voyage.hpp>

#include "wave10c_scenario_abi.hpp"

namespace {

using namespace bof3::wave10c_abi;

extern "C" {
void Char_HPLose(bof3::i32 amount, bof3::i32 char_id);
void SND_StartDecrescendo(bof3::i32 sep, bof3::i32 seq, bof3::i32 level, bof3::i32 ticks);
void SND_BGMRequest(bof3::i32 id);
bof3::i32 Area_HeightSample(bof3::i32 x, bof3::i32 y);
void Area_RunLoadingFrame(void);
void Area_CellRefreshGrid(void);
void EMI_ArchiveLoad(bof3::i32 slot_id);
bof3::i32 EMI_IsReady(void);
void SYS_ThreadWait(bof3::i32 ticks);
bof3::i32 Scene_SpawnActor__emi_scenario_scena14_00(bof3::u8 type, bof3::i16 ax, bof3::i16 ay, bof3::i16 az,
                                                    bof3::u8 layer, bof3::i32 vx);

extern bof3::u8 g_BGMTracks[];
extern bof3::u8 g_RouteSpeedScale[];
extern bof3::u8 g_ScrollActor[];
extern bof3::u8 g_Actors[];
extern bof3::u8 g_AreaMap[];
extern bof3::u8* g_ScriptActor;
extern bof3::u8 g_CharSlot[];
extern bof3::u8 g_SceneActorSlot__emi_scenario_scena13_00;
extern bof3::u8 g_SceneActorSlot__emi_scenario_scena14_00;
extern const void* const native_data_export_801FEA6C__emi_scenario_scena08_00;
} // extern "C"

inline constexpr bof3::usize kCharSlotNinaAdult = 8u;
inline constexpr bof3::usize kPartyActorBaseOffset = 30u * kActorStride;

bof3::u8& ogre_cam_slot() noexcept {
    return *static_cast<bof3::u8*>(const_cast<void*>(native_data_export_801FEA6C__emi_scenario_scena08_00));
}

void decrescendo_current_bgm(void* /*u*/, bof3::i32 level, bof3::i32 ticks) noexcept {
    const bof3::usize id = read_at<bof3::u8>(g_SaveData, kSaveBgmIdOffset);
    const bof3::u8* tr = g_BGMTracks + (id * kBgmTrackStride);
    SND_StartDecrescendo(tr[kBgmTrackSepOffset], tr[kBgmTrackSeqOffset], level, ticks);
}

void stop_current_bgm(void* /*u*/) noexcept {
    const bof3::usize id = read_at<bof3::u8>(g_SaveData, kSaveBgmIdOffset);
    const bof3::u8* tr = g_BGMTracks + (id * kBgmTrackStride);
    SND_SeqStop(tr[kBgmTrackSepOffset], tr[kBgmTrackSeqOffset]);
}

void spawn_simple_actor(bof3::u8 slot, bof3::u8 type) noexcept {
    bof3::u8* dst = g_SpawnedActors + (static_cast<bof3::usize>(slot) * kSpawnedStride);
    write_at<bof3::u8>(dst, kSpawnedFlagsOffset, bof3::domain::scenario::kActorInUse);
    write_at<bof3::u8>(dst, kSpawnedTypeOffset, type);
}

void spawn_mine_dragon_actor(void* /*u*/, bof3::u8 slot) noexcept {
    bof3::u8* dst = g_SpawnedActors + (static_cast<bof3::usize>(slot) * kSpawnedStride);
    const bof3::i32 x = bof3::domain::scenario::tile_half_coord(21);
    const bof3::i32 y = bof3::domain::scenario::tile_half_coord(65);
    write_at<bof3::i32>(dst, kSpawnedPosXOffset, x);
    write_at<bof3::u8>(dst, kSpawnedFlagsOffset, bof3::domain::scenario::kActorInUse);
    write_at<bof3::u8>(dst, kSpawnedTypeOffset, 0x51u);
    write_at<bof3::u8>(dst, kSpawnedModeOffset, 0u);
    write_at<bof3::i32>(dst, kSpawnedPosYOffset, y);
    write_at<bof3::i32>(dst, kSpawnedPosZOffset, bof3::domain::scenario::tile_coord(Area_HeightSample(x, y)));
}

void wrap_lift_scroll_impl(void* /*u*/) noexcept {
    if (read_at<bof3::i32>(g_AreaCamera, kCamXOffset) != 0x77FF) {
        return;
    }
    const bof3::i32 delta = bof3::domain::scenario::tile_coord(20);
    write_at<bof3::i32>(g_AreaCamera, kCamXOffset, 0x63FF);
    write_at<bof3::i16>(g_AreaMap, kAreaMapTileOriginXOffset,
                        static_cast<bof3::i16>(read_at<bof3::i16>(g_AreaMap, kAreaMapTileOriginXOffset) + 20));
    const bof3::i32 scroll_x = read_at<bof3::i32>(g_AreaCamera, kCamScrollXOffset) + delta;
    const bof3::i32 scroll_y = read_at<bof3::i32>(g_AreaCamera, kCamScrollYOffset);
    write_at<bof3::i32>(g_AreaCamera, kCamScrollXOffset, scroll_x);
    write_at<bof3::i32>(g_ScrollActor, kScrollActorPosXOffset,
                        read_at<bof3::i32>(g_ScrollActor, kScrollActorPosXOffset) + delta);
    const bof3::i32 h = Area_HeightSample(scroll_x, scroll_y);
    write_at<bof3::i16>(g_ScrollActor, kScrollActorPosZOffset + 2u, static_cast<bof3::i16>(h));
    Area_ScrollAdvance(h);
    Area_CellRefreshGrid();
    const bof3::i32 focus_x = read_at<bof3::i32>(g_Actors, kPartyActorBaseOffset + kActorPosXOffset) + delta;
    const bof3::i32 focus_y = read_at<bof3::i32>(g_Actors, kPartyActorBaseOffset + kActorPosYOffset);
    write_at<bof3::i32>(g_Actors, kPartyActorBaseOffset + kActorPosXOffset, focus_x);
    write_at<bof3::i16>(g_Actors, kPartyActorBaseOffset + kActorPosZOffset + 2u,
                        static_cast<bof3::i16>(Area_HeightSample(focus_x, focus_y)));
}

} // namespace

extern "C" {

void Scene_RunBoatVoyage(void) {
    const bof3::domain::scenario::shisu_voyage::BoatOps ops{
        .lead_facing = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_Game, kMemberFacingOffset); },
        .reset_camera_offset_y =
            [](void*) {
                write_at<bof3::u8>(g_AreaCameraMotion, kCamMotRefreshOffset, 2u);
                write_at<bof3::i16>(g_AreaCameraMotion, kCamMotOffsetYOffset, 0);
            },
        .camera_moving = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_AreaCameraMotion, kCamMotMovingOffset); },
    };
    run_with_host(
        [&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::shisu_voyage::step_boat_voyage(h, ops); });
}

void Scene_RunBoatArrival(void) {
    run_with_host([](bof3::domain::scenario::Host& h) { bof3::domain::scenario::shisu_voyage::step_boat_arrival(h); });
}

void Scene_RunParchShisu(void) {
    const bof3::domain::scenario::parch_shisu::ParchOps ops{
        .lose_ryu_adult_hp = [](void*, bof3::u16 amt) { Char_HPLose(amt, bof3::domain::scenario::kCharRyuAdult); },
    };
    run_with_host(
        [&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::parch_shisu::step_parch_shisu(h, ops); });
}

void Scene_ModeIdleSlot7__emi_scenario_scena11_00(void) {}

void Scene_OgreRoadRun(void) {
    const bof3::domain::scenario::ogre_road::OgreOps ops{
        .decrescendo_current_bgm = &decrescendo_current_bgm,
        .active_cam_slot = [](void*) -> bof3::u8 { return ogre_cam_slot(); },
        .set_active_cam_slot = [](void*, bof3::u8 s) { ogre_cam_slot() = s; },
        .spawned_flags = [](void*, bof3::u8 s) -> bof3::u8 {
            return read_at<bof3::u8>(g_SpawnedActors,
                                     (static_cast<bof3::usize>(s) * kSpawnedStride) + kSpawnedFlagsOffset);
        },
        .spawn_cam_with_angles = &spawn_camera,
        .spawn_ogre_actor =
            [](void*, bof3::u8 s) {
                spawn_simple_actor(s, 0x5Fu);
                write_at<bof3::u8>(g_SpawnedActors, (static_cast<bof3::usize>(s) * kSpawnedStride) + kSpawnedModeOffset,
                                   0u);
            },
        .camera_angle_x = [](void*) -> bof3::i16 { return read_at<bof3::i16>(g_AreaCamera, kCamAngleXOffset); },
        .camera_angle_y = [](void*) -> bof3::i16 { return read_at<bof3::i16>(g_AreaCamera, kCamAngleYOffset); },
        .camera_angle_z = [](void*) -> bof3::i16 { return read_at<bof3::i16>(g_AreaCamera, kCamAngleZOffset); },
    };
    run_with_host([&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::ogre_road::step_ogre_road(h, ops); });
}

void Scene_RunMineDragon(void) {
    const bof3::domain::scenario::mine_dragon::MineDragonOps ops{
        .prepare_camera_scroll =
            [](void*) {
                write_at<bof3::i32>(g_AreaCamera, kCamScrollXOffset, read_at<bof3::i32>(g_Game, kMemberPosXOffset));
                write_at<bof3::i32>(g_AreaCamera, kCamScrollYOffset, read_at<bof3::i32>(g_Game, kMemberPosYOffset));
                write_at<bof3::i16>(g_AreaCameraMotion, kCamMotSpeedOffset,
                                    static_cast<bof3::i16>(static_cast<bof3::i32>(g_RouteSpeedScale[4]) << 3));
            },
        .camera_moving = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_AreaCameraMotion, kCamMotMovingOffset); },
        .snap_party_and_advance =
            [](void*) {
                const bof3::i32 sx = read_at<bof3::i32>(g_AreaCamera, kCamScrollXOffset);
                const bof3::i32 sy = read_at<bof3::i32>(g_AreaCamera, kCamScrollYOffset);
                write_at<bof3::i32>(g_ScrollActor, kScrollActorPosXOffset, sx);
                write_at<bof3::i32>(g_ScrollActor, kScrollActorPosYOffset, sy);
                write_at<bof3::i16>(g_ScrollActor, kScrollActorPosZOffset + 2u,
                                    static_cast<bof3::i16>(Area_HeightSample(sx, sy)));
                Area_ScrollAdvance(Area_HeightSample(sx, sy));
            },
        .spawn_dragon_actor = &spawn_mine_dragon_actor,
        .decrescendo_current_bgm = &decrescendo_current_bgm,
        .stop_current_bgm = &stop_current_bgm,
        .load_archive_blocking =
            [](void*, bof3::u32 slot_id) {
                EMI_ArchiveLoad(static_cast<bof3::i32>(slot_id));
                while (EMI_IsReady() == 0) {
                    Area_RunLoadingFrame();
                    SYS_ThreadWait(1);
                }
            },
        .spawn_dragon_end_actor = [](void*, bof3::u8 s) { spawn_simple_actor(s, 0x63u); },
        .set_found_gene_flag = [](void*, bof3::u32 b) { SYS_SetFlag(g_SaveData + kSaveFoundGenesOffset, b); },
    };
    run_with_host(
        [&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::mine_dragon::step_mine_dragon(h, ops); });
}

void Scene_RunFactoryBoss(void) {
    const bof3::domain::scenario::momo_tower::FactoryOps ops{
        .member2_field_mode = [](void*) -> bof3::u8 {
            return read_at<bof3::u8>(g_Game, (2u * kMemberStride) + kMemberFieldModeOffset);
        },
        .spawn_slug_actor = [](void*, bof3::u8 s) { spawn_simple_actor(s, 0x9Au); },
    };
    run_with_host(
        [&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::momo_tower::step_factory_boss(h, ops); });
}

void Scene_RunPlantCamp(void) {
    run_with_host([](bof3::domain::scenario::Host& h) { bof3::domain::scenario::momo_tower::step_plant_camp(h); });
}

void Scene_DragnierSurfaceRun(void) {
    const bof3::domain::scenario::dragnier_surface::DragnierOps ops{
        .actor_slot = [](void*) -> bof3::u8 { return g_SceneActorSlot__emi_scenario_scena13_00; },
        .set_actor_slot = [](void*, bof3::u8 s) { g_SceneActorSlot__emi_scenario_scena13_00 = s; },
        .spawned_flags = [](void*, bof3::u8 s) -> bof3::u8 {
            return read_at<bof3::u8>(g_SpawnedActors,
                                     (static_cast<bof3::usize>(s) * kSpawnedStride) + kSpawnedFlagsOffset);
        },
        .spawn_cam_current =
            [](void*, bof3::u8 s, bof3::i32 az, bof3::u8 layer) {
                spawn_camera(nullptr, s,
                             {read_at<bof3::i16>(g_AreaCamera, kCamAngleXOffset),
                              read_at<bof3::i16>(g_AreaCamera, kCamAngleYOffset), az, layer});
            },
        .spawn_cut_actor =
            [](void*, bof3::u8 s) {
                bof3::u8* dst = g_SpawnedActors + (static_cast<bof3::usize>(s) * kSpawnedStride);
                write_at<bof3::u8>(dst, kSpawnedFlagsOffset, bof3::domain::scenario::kActorInUse);
                write_at<bof3::u8>(dst, kSpawnedTypeOffset, 0x31u);
                write_at<bof3::i32>(dst, kSpawnedCamXOffset, -0x2AA);
                write_at<bof3::i32>(dst, kSpawnedCamYOffset, read_at<bof3::i16>(g_AreaCamera, kCamAngleYOffset));
                write_at<bof3::i32>(dst, kSpawnedCamZOffset, read_at<bof3::i16>(g_AreaCamera, kCamAngleZOffset));
                write_at<bof3::i32>(dst, kSpawnedVxOffset, 0);
                write_at<bof3::u8>(dst, kSpawnedLayerOffset, 0x3Cu);
            },
        .spawn_typed_actor = [](void*, bof3::u8 s, bof3::u8 t) { spawn_simple_actor(s, t); },
        .set_cam_tilt =
            [](void*, bof3::i16 ax, bof3::i16 oz) {
                write_at<bof3::i16>(g_AreaCamera, kCamAngleXOffset, ax);
                write_at<bof3::i16>(g_AreaCameraMotion, kCamMotOffsetZOffset, oz);
            },
        .snap_member2_from_script_actor =
            [](void*) {
                const bof3::i32 sx = read_at<bof3::i32>(g_ScriptActor, kActorPosXOffset);
                const bof3::i32 sy = read_at<bof3::i32>(g_ScriptActor, kActorPosYOffset);
                const bof3::usize base = 2u * kMemberStride;
                write_at<bof3::i32>(g_Game, base + kMemberPosXOffset, sx);
                write_at<bof3::i32>(g_Game, base + kMemberPosYOffset, sy);
                write_at<bof3::i16>(g_Game, base + 0x3Cu + 2u, static_cast<bof3::i16>(Area_HeightSample(sx, sy)));
                write_at<bof3::u8>(g_ScriptActor, kActorFlagsOffset, 0u);
            },
    };
    run_with_host([&](bof3::domain::scenario::Host& h) {
        bof3::domain::scenario::dragnier_surface::step_dragnier_surface(h, ops);
    });
}

void Scene_OasisRun(void) {
    const bof3::domain::scenario::desert_lift::OasisOps ops{
        .clear_nina_fatigue =
            [](void*) {
                const bof3::usize slot = g_CharSlot[kCharSlotNinaAdult];
                g_SaveData[kSaveCharsOffset + (slot * kSaveCharStride) + kSaveCharFatigueOffset] = 0u;
            },
        .thread_wait_one = [](void*) { SYS_ThreadWait(1); },
    };
    run_with_host([&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::desert_lift::step_oasis(h, ops); });
}

void Scene_CaerXhanLiftRun(void) {
    const bof3::domain::scenario::desert_lift::LiftOps ops{
        .spawn_lift_camera = [](void*, bof3::i16 ax, bof3::i16 az, bof3::u8 layer) -> bof3::u8 {
            return static_cast<bof3::u8>(Scene_SpawnActor__emi_scenario_scena14_00(
                0x13u, ax, read_at<bof3::i16>(g_AreaCamera, kCamAngleYOffset), az, layer, 0));
        },
        .set_scene_event_flag = [](void*, bof3::u32 b) { SYS_SetFlag(g_SaveData + kSaveSceneEventFlagsOffset, b); },
        .actor_slot = [](void*) -> bof3::u8 { return g_SceneActorSlot__emi_scenario_scena14_00; },
        .set_actor_slot = [](void*, bof3::u8 s) { g_SceneActorSlot__emi_scenario_scena14_00 = s; },
        .spawn_lift_actor = [](void*, bof3::u8 s) { spawn_simple_actor(s, 0x8Du); },
        .set_lift_actor_mode =
            [](void*, bof3::u8 s, bof3::u8 m) {
                write_at<bof3::u8>(g_SpawnedActors, (static_cast<bof3::usize>(s) * kSpawnedStride) + kSpawnedModeOffset,
                                   m);
            },
        .halve_camera_speed =
            [](void*) {
                const bof3::i16 cur = read_at<bof3::i16>(g_AreaCameraMotion, kCamMotSpeedOffset);
                write_at<bof3::i16>(g_AreaCameraMotion, kCamMotSpeedOffset, static_cast<bof3::i16>(cur / 2));
            },
        .bgm_request = [](void*, bof3::i32 id) { SND_BGMRequest(id); },
        .emi_ready = [](void*) -> bof3::u8 { return static_cast<bof3::u8>(EMI_IsReady()); },
        .wrap_lift_scroll = &wrap_lift_scroll_impl,
    };
    run_with_host(
        [&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::desert_lift::step_caer_xhan_lift(h, ops); });
}

} // extern "C"
