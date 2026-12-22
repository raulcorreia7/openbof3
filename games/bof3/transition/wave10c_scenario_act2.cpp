#include <bof3/domain/scenario/arena_entry.hpp>
#include <bof3/domain/scenario/emitai_match.hpp>
#include <bof3/domain/scenario/fairy_dolphin.hpp>
#include <bof3/domain/scenario/garr_match.hpp>
#include <bof3/domain/scenario/gisshan_camp.hpp>
#include <bof3/domain/scenario/shisu_voyage.hpp>
#include <bof3/domain/scenario/wyndia_castle.hpp>

#include "wave10c_scenario_abi.hpp"

namespace {

using namespace bof3::wave10c_abi;

extern "C" {
void SND_StartVolumeSweep(bof3::i32 voice);
void SND_VoiceDecreaseTargetVolume(bof3::i32 voice, bof3::i32 step);
bof3::i32 Item_Count(bof3::u32 category, bof3::u32 item_id, bof3::i32 mode);

extern bof3::u8 g_SndVoiceTargetVolume[];
extern bof3::u8 g_SndVoiceVolume[];
extern bof3::u8 g_Actors[];
extern bof3::u8 g_CharIndicatorHeights[];
extern bof3::u8 g_SceneVolcanoSpawns[];
} // extern "C"

inline constexpr bof3::usize kVolcanoSpawnStride = 6u;
inline constexpr bof3::usize kVolcanoXOffset = 0u;
inline constexpr bof3::usize kVolcanoYOffset = 2u;
inline constexpr bof3::usize kVolcanoTimerOffset = 4u;

void spawn_lead_indicator(void* /*u*/, bof3::u8 slot) noexcept {
    bof3::u8* dst = g_SpawnedActors + (static_cast<bof3::usize>(slot) * kSpawnedStride);
    const bof3::u8 char_id = read_at<bof3::u8>(g_Game, kMemberCharIdOffset);
    write_at<bof3::u8>(dst, kSpawnedFlagsOffset, bof3::domain::scenario::kActorInUse);
    write_at<bof3::u8>(dst, kSpawnedTypeOffset, 6u);
    write_at<bof3::u8>(dst, kSpawnedAreaSlotOffset, 1u);
    write_at<bof3::i32>(dst, kSpawnedVxOffset, 0);
    write_at<bof3::i32>(dst, kSpawnedSelectionOffset, static_cast<bof3::i32>(g_CharIndicatorHeights[char_id]));
    write_at<bof3::i16>(dst, kSpawnedScreenXOffset, read_at<bof3::i16>(g_Game, kMemberScreenXOffset));
    write_at<bof3::i16>(dst, kSpawnedScreenYOffset, read_at<bof3::i16>(g_Game, kMemberScreenYOffset));
}

void spawn_volcano_pillar(void* /*u*/, bof3::u8 slot) noexcept {
    bof3::u8* dst = g_SpawnedActors + (static_cast<bof3::usize>(slot) * kSpawnedStride);
    write_at<bof3::u8>(dst, kSpawnedFlagsOffset, bof3::domain::scenario::kActorInUse);
    write_at<bof3::u8>(dst, kSpawnedTypeOffset, 0x3Bu);
    write_at<bof3::i32>(dst, kSpawnedPosXOffset, read_at<bof3::i32>(g_Actors, kActorPosXOffset));
    write_at<bof3::i32>(dst, kSpawnedPosYOffset, read_at<bof3::i32>(g_Actors, kActorPosYOffset));
    write_at<bof3::i32>(dst, kSpawnedPosZOffset,
                        read_at<bof3::i32>(g_Actors, kActorPosZOffset) + bof3::domain::scenario::tile_coord(256));
}

void spawn_cam_current_z(void* /*u*/, bof3::u8 slot, bof3::i32 angle_x, bof3::u8 layer) noexcept {
    const bof3::domain::scenario::SpawnCameraSpec spec{
        .angle_x = angle_x,
        .angle_y = read_at<bof3::i16>(g_AreaCamera, kCamAngleYOffset),
        .angle_z = read_at<bof3::i16>(g_AreaCamera, kCamAngleZOffset),
        .layer = layer,
    };
    spawn_camera(nullptr, slot, spec);
}

void spawn_volcano_rocks(void* /*u*/, bof3::u16 timer) noexcept {
    for (bof3::usize i = 0u; i < bof3::domain::scenario::gisshan_camp::kVolcanoSpawnCount; ++i) {
        const bof3::u8* entry = g_SceneVolcanoSpawns + (i * kVolcanoSpawnStride);
        if (read_at<bof3::u16>(entry, kVolcanoTimerOffset) != timer) {
            continue;
        }
        const bof3::u8 slot = Actor_FindFreeSpawned();
        if (slot == bof3::domain::scenario::kSlotNone) {
            break;
        }
        bof3::u8* dst = g_SpawnedActors + (static_cast<bof3::usize>(slot) * kSpawnedStride);
        write_at<bof3::u8>(dst, kSpawnedFlagsOffset, bof3::domain::scenario::kActorInUse);
        write_at<bof3::u8>(dst, kSpawnedTypeOffset, 0x18u);
        write_at<bof3::u8>(dst, kSpawnedLinkOffset, 0x18u);
        write_at<bof3::i16>(dst, kSpawnedPosXOffset + 2u, read_at<bof3::i16>(entry, kVolcanoXOffset));
        write_at<bof3::i16>(dst, kSpawnedPosYOffset + 2u, read_at<bof3::i16>(entry, kVolcanoYOffset));
        SND_SEPlay(bof3::domain::scenario::area_se(2u) + static_cast<bof3::u32>(i % 3u));
    }
}

} // namespace

extern "C" {

void Scene_WyndiaCastleRun(void) {
    const bof3::domain::scenario::wyndia_castle::CastleOps ops{
        .camera_moving = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_AreaCameraMotion, kCamMotMovingOffset); },
    };
    run_with_host(
        [&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::wyndia_castle::step_wyndia_castle(h, ops); });
}

void Scene_PromptArenaEntry(void) {
    run_with_host(
        [](bof3::domain::scenario::Host& h) { bof3::domain::scenario::arena_entry::step_prompt_arena_entry(h); });
}

void Scene_ModeIdleSlot15__emi_scenario_scena05_00(void) {}

void Scene_SwapArenaPartner(void) {
    run_with_host(
        [](bof3::domain::scenario::Host& h) { bof3::domain::scenario::arena_entry::step_swap_arena_partner(h); });
}

void Scene_RunGarrMatch(void) {
    const bof3::domain::scenario::garr_match::GarrOps ops{
        .lead_pos_x = [](void*) -> bof3::i32 { return read_at<bof3::i32>(g_Game, kMemberPosXOffset); },
        .lead_pos_y = [](void*) -> bof3::i32 { return read_at<bof3::i32>(g_Game, kMemberPosYOffset); },
    };
    run_with_host(
        [&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::garr_match::step_garr_match(h, ops); });
}

void Scene_ShowGarrPrompt(void) {
    run_with_host([](bof3::domain::scenario::Host& h) { bof3::domain::scenario::garr_match::show_garr_prompt(h); });
}

void Scene_EmitaiFightRun(void) {
    const bof3::domain::scenario::emitai_match::EmitaiOps ops{
        .init_voice16 =
            [](void*) {
                g_SndVoiceTargetVolume[16] = 0x7Fu;
                g_SndVoiceVolume[16] = 0u;
            },
        .sweep_voice16 =
            [](void*) {
                SND_VoiceDecreaseTargetVolume(0x10, 4);
                SND_StartVolumeSweep(0x10);
            },
        .voice16_target = [](void*) -> bof3::i8 { return static_cast<bof3::i8>(g_SndVoiceTargetVolume[16]); },
    };
    run_with_host(
        [&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::emitai_match::step_emitai_fight(h, ops); });
}

void Scene_FairyVillageDolphinRun(void) {
    run_with_host(
        [](bof3::domain::scenario::Host& h) { bof3::domain::scenario::fairy_dolphin::step_fairy_dolphin(h); });
}

void Scene_RunGisshanBattle(void) {
    const bof3::domain::scenario::gisshan_camp::GisshanOps ops{
        .spawn_lead_indicator = &spawn_lead_indicator,
        .set_member0_param = [](void*, bof3::u8 s) { write_at<bof3::u8>(g_Game, kMemberParamVarsOffset, s); },
        .member0_param = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_Game, kMemberParamVarsOffset); },
        .spawned_flags = [](void*, bof3::u8 s) -> bof3::u8 {
            return read_at<bof3::u8>(g_SpawnedActors,
                                     (static_cast<bof3::usize>(s) * kSpawnedStride) + kSpawnedFlagsOffset);
        },
        .spawn_volcano_pillar = &spawn_volcano_pillar,
        .spawn_camera_current_z = &spawn_cam_current_z,
        .spawn_volcano_rocks = &spawn_volcano_rocks,
    };
    run_with_host(
        [&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::gisshan_camp::step_gisshan_battle(h, ops); });
}

void Scene_RunUrkanCamp(void) {
    run_with_host([](bof3::domain::scenario::Host& h) { bof3::domain::scenario::gisshan_camp::step_urkan_camp(h); });
}

void Scene_ShisuIngredientsRun(void) {
    const bof3::domain::scenario::shisu_voyage::ShisuOps ops{
        .item_count = [](void*, bof3::u32 c, bof3::u32 id, bof3::i32 m) -> bof3::u16 {
            return static_cast<bof3::u16>(Item_Count(c, id, m));
        },
    };
    run_with_host(
        [&](bof3::domain::scenario::Host& h) { bof3::domain::scenario::shisu_voyage::step_shisu_ingredients(h, ops); });
}

} // extern "C"
