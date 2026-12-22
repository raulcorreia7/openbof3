#include <bof3/domain/actor/actor_pool.hpp>
#include <bof3/domain/actor/actor_tint_fade.hpp>
#include <bof3/domain/actor/camera_pan.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::domain::actor;

} // namespace

TEST_CASE("domain::actor: literal LP64 offsets and spawned actor lifecycle") {
    CHECK(kSpawnedStride == 0x88u);
    CHECK(kSpawnedSlotCount == 20u);
    CHECK(kPaletteFadeStride == 0x10u);
    CHECK(kPaletteOwnerFlagsOffset == 0x24u);
    CHECK(kPaletteOwnerSavedByteOffset == 0x27u);

    std::array<bof3::u8, kSpawnedSlotCount * kSpawnedStride> spawned{};
    CHECK(find_free_spawned(spawned.data()) == 0u);

    const std::array<bof3::u8, 7> req = {0u, 0x12u, 1u, 10u, 0u, 20u, 3u};
    create_spawned_actor(spawned.data(), req.data(), [](bof3::i32, bof3::i32) { return 42; });
    CHECK(find_free_spawned(spawned.data()) == 1u);
    CHECK(read_at<bof3::u8>(spawned.data(), kSpawnedTypeOffset) == 0x12u);
    CHECK(read_at<bof3::i32>(spawned.data(), kSpawnedPosXOffset) == ((10 << 16) | 0x8000));
    CHECK(read_at<bof3::i32>(spawned.data(), kSpawnedPosYOffset) == (20 << 16));
    CHECK(read_at<bof3::i16>(spawned.data(), kSpawnedPosZOffset + 2u) == 42);
    CHECK(read_at<bof3::u8>(spawned.data(), kSpawnedLinkOffset) == 3u);

    std::array<bof3::u8, 0xA8> self{};
    std::array<bof3::u8, 0x40> game{};
    write_at<bof3::u8>(self.data(), kActorScreenYOffset, 0u);
    write_at<bof3::u8>(game.data(), kGameMember0ScreenYOffset, 56u);
    spawn_scene_actor(self.data(), spawned.data(), game.data(), 7);
    CHECK(read_at<bof3::u8>(self.data(), kActorParamOffset) == 1u);
    bof3::u8* slot1 = spawned_actor_ptr(spawned.data(), 1u);
    CHECK(read_at<bof3::u8>(slot1, kSpawnedTypeOffset) == 0x19u);
    CHECK(read_at<bof3::i8>(slot1, kSpawnedAreaSlotOffset) == 7);
    CHECK(read_at<bof3::i32>(slot1, kSpawnedSelectionOffset) == (-8 + 0x28));

    clear_all_spawned(spawned.data());
    CHECK(find_free_spawned(spawned.data()) == 0u);
}

TEST_CASE("domain::actor: palette fade clamping and camera pan/zoom progression") {
    std::array<bof3::u8, kPaletteFadeCount * kPaletteFadeStride> fades{};
    std::array<bof3::u16, 512> palette{};
    std::array<bof3::u8, 0x30> owner{};

    palette[1] = static_cast<bof3::u16>((2u << 10) | (30u << 5) | 5u);
    write_at<bof3::u8>(fades.data(), kPaletteFadeFlagsOffset, kPaletteFadeActive | 0x40u | 0x80u);
    write_at<bof3::u8>(fades.data(), kPaletteFadeTableIndexOffset, 0u);
    write_at<bof3::u8>(fades.data(), kPaletteFadeSavedByteOffset, 0u);
    write_at<bof3::u8>(fades.data(), kPaletteFadeCellIndexOffset, 1u);
    write_at<bof3::i8>(fades.data(), kPaletteFadeROffset, -10);
    write_at<bof3::i8>(fades.data(), kPaletteFadeGOffset, 10);
    write_at<bof3::i8>(fades.data(), kPaletteFadeBOffset, 3);
    write_at<bof3::u8*>(fades.data(), kPaletteFadeTargetOffset, owner.data());

    bof3::u8 pending = 0u;
    apply_all_palette_fades(fades.data(), palette.data(), pending);
    CHECK(pending == 1u);
    CHECK(palette[16] == 0u);
    CHECK(palette[17] == static_cast<bof3::u16>((5u << 10) | (31u << 5) | 0u));
    CHECK(read_at<bof3::u8>(owner.data(), kPaletteOwnerSavedByteOffset) == 1u);
    CHECK((read_at<bof3::u8>(owner.data(), kPaletteOwnerFlagsOffset) & 0x04u) != 0u);

    std::array<bof3::u8, 0xA8> self{};
    std::array<bof3::u8, 0x44> area_cam{};
    bof3::i32 origin[3] = {};
    bof3::i32 step[3] = {};
    bof3::i16 offset_z = 0;
    bof3::u8 refresh = 0u;
    bof3::u8 flags = 0u;
    const CameraOrbitState cam{area_cam.data(), origin, step, &offset_z, &refresh, &flags};

    write_at<bof3::u8>(self.data(), kActorTimerOffset, 2u);
    write_at<bof3::i32>(self.data(), kActorAngleXOffset, 100);
    write_at<bof3::i32>(self.data(), kActorVelXOffset, 40);
    start_camera_pan_zoom(self.data(), cam);
    CHECK(read_at<bof3::u8>(self.data(), kActorModeOffset) == kCameraAnglePanModeStep);
    CHECK((flags & kScenarioStateCameraMoving) != 0u);
    step_camera_pan_zoom(self.data(), cam);
    CHECK(offset_z == 20);
    step_camera_pan_zoom(self.data(), cam);
    CHECK(offset_z == 40);
    step_camera_pan_zoom(self.data(), cam);
    CHECK(read_at<bof3::u8>(self.data(), kActorModeOffset) == kCameraAnglePanModeEnd);
    end_camera_pan_zoom(self.data(), cam);
    CHECK(read_at<bof3::i16>(area_cam.data(), kAreaCameraAngleVxOffset) == 100);
    CHECK((flags & kScenarioStateCameraMoving) == 0u);
}
