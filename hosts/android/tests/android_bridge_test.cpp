#include "bridge.hpp"

#include <doctest/doctest.h>

namespace {

TEST_CASE("android_host: SAF URI normalization and touch safe-area clamping") {
    CHECK(android_host::NormalizeSafUri("file:///storage/emulated/0/disc.cue") == "/storage/emulated/0/disc.cue");
    CHECK(android_host::NormalizeSafUri("content://com.android.externalstorage.documents/tree/primary") ==
          "saf:/com.android.externalstorage.documents/tree/primary");
    CHECK(android_host::NormalizeSafUri("/data/local/disc") == "/data/local/disc");

    const auto rect = android_host::ComputeTouchSafeViewport({2400u, 1080u}, 96, 24, 48, 36);
    CHECK(rect.x == 96);
    CHECK(rect.y == 24);
    CHECK(rect.width == 2256);
    CHECK(rect.height == 1020);

    const auto clamped = android_host::ComputeTouchSafeViewport({800u, 600u}, 9999, 9999, 9999, 9999);
    CHECK(clamped.width >= 1);
    CHECK(clamped.height >= 1);
}

TEST_CASE("android_host: BuildAndroidClientArgs maps SAF URI and scaling flags") {
    android_host::AndroidLaunchParams params{};
    params.disc_uri = "content://provider/disc";
    params.save_dir = "/data/user/0/org.engine.client/files/saves";
    params.difficulty = "dynamic";
    params.dragon_tier = 8;
    params.widescreen = true;
    params.mute = false;

    const auto args = android_host::BuildAndroidClientArgs(params);
    REQUIRE(args.size() >= 11u);
    CHECK(args[0] == "android_client");
    CHECK(args[1] == "--disc");
    CHECK(args[2] == "saf:/provider/disc");
    CHECK(args[3] == "--save-dir");
    CHECK(args[5] == "--difficulty");
    CHECK(args[6] == "dynamic");
    CHECK(args[7] == "--dragon-tier");
    CHECK(args[8] == "8");
    CHECK(args[9] == "--widescreen");
    CHECK(args[10] == "on");
}

TEST_CASE("android_host: ValidateAndroidDiscImport enforces SAF grant, companions, size, and traversal") {
    constexpr core::u64 kValidDiscBytes = 650u * 1024u * 1024u;

    android_host::AndroidDiscImportRequest valid_iso{};
    valid_iso.primary_uri = "content://com.android.externalstorage.documents/document/primary%3Adisc.iso";
    valid_iso.grant_persisted = true;
    valid_iso.byte_size = kValidDiscBytes;
    CHECK(android_host::ValidateAndroidDiscImport(valid_iso).has_value());

    android_host::AndroidDiscImportRequest valid_cue{};
    valid_cue.primary_uri = "content://provider/tree/game/disc.cue";
    valid_cue.companion_uris = {"content://provider/tree/game/disc.bin"};
    valid_cue.grant_persisted = true;
    valid_cue.byte_size = kValidDiscBytes;
    CHECK(android_host::ValidateAndroidDiscImport(valid_cue).has_value());

    // Empty primary URI rejected.
    auto empty_uri = valid_iso;
    empty_uri.primary_uri.clear();
    CHECK_FALSE(android_host::ValidateAndroidDiscImport(empty_uri).has_value());

    // Revoked / unpersisted SAF grant rejected.
    auto revoked = valid_iso;
    revoked.grant_persisted = false;
    CHECK_FALSE(android_host::ValidateAndroidDiscImport(revoked).has_value());

    // Zero byte size rejected.
    auto zero_size = valid_iso;
    zero_size.byte_size = 0u;
    CHECK_FALSE(android_host::ValidateAndroidDiscImport(zero_size).has_value());

    // .cue without companion track URI rejected (case-insensitive).
    auto cue_no_companion = valid_cue;
    cue_no_companion.companion_uris.clear();
    CHECK_FALSE(android_host::ValidateAndroidDiscImport(cue_no_companion).has_value());
    cue_no_companion.primary_uri = "content://provider/tree/game/DISC.CUE";
    cue_no_companion.companion_uris = {"   "};
    CHECK_FALSE(android_host::ValidateAndroidDiscImport(cue_no_companion).has_value());

    // Path traversal in primary or companion URI rejected.
    auto traversal_primary = valid_iso;
    traversal_primary.primary_uri = "content://provider/../secret/disc.iso";
    CHECK_FALSE(android_host::ValidateAndroidDiscImport(traversal_primary).has_value());
    auto encoded_traversal = valid_iso;
    encoded_traversal.primary_uri = "content://provider/%2e%2e/secret/disc.iso";
    CHECK_FALSE(android_host::ValidateAndroidDiscImport(encoded_traversal).has_value());
    auto traversal_companion = valid_cue;
    traversal_companion.companion_uris = {"content://provider/game/../other.bin"};
    CHECK_FALSE(android_host::ValidateAndroidDiscImport(traversal_companion).has_value());
}

TEST_CASE("android_host: rotation viewport insets, touch config clamping, and lifecycle recovery") {
    constexpr core::u32 kLandscapeW = 2400u;
    constexpr core::u32 kLandscapeH = 1080u;
    constexpr core::i32 kNotchInset = 112;
    constexpr core::i32 kNavInset = 48;
    constexpr core::i32 kStatusInset = 32;
    constexpr core::i32 kGestureInset = 64;

    const auto landscape =
        android_host::ComputeTouchSafeViewport({kLandscapeW, kLandscapeH}, kNotchInset, 0, kNavInset, kGestureInset);
    CHECK(landscape.x == kNotchInset);
    CHECK(landscape.y == 0);
    CHECK(landscape.width == static_cast<core::i32>(kLandscapeW) - kNotchInset - kNavInset);
    CHECK(landscape.height == static_cast<core::i32>(kLandscapeH) - kGestureInset);

    // Rotated 90 degrees into portrait: notch moves to top inset.
    const auto portrait =
        android_host::ComputeTouchSafeViewport({kLandscapeH, kLandscapeW}, 0, kNotchInset + kStatusInset, 0, kNavInset);
    CHECK(portrait.x == 0);
    CHECK(portrait.y == kNotchInset + kStatusInset);
    CHECK(portrait.width == static_cast<core::i32>(kLandscapeH));
    CHECK(portrait.height == static_cast<core::i32>(kLandscapeW) - kNotchInset - kStatusInset - kNavInset);

    constexpr core::i32 kLowOutOfRange = -50;
    constexpr core::i32 kHighOutOfRange = 500;
    android_host::TouchPadConfig low_cfg{};
    low_cfg.opacity = kLowOutOfRange;
    low_cfg.scale = kLowOutOfRange;
    low_cfg.layout = kLowOutOfRange;
    low_cfg.stick_mode = kLowOutOfRange;
    low_cfg.Clamp();
    CHECK(low_cfg.opacity == 0);
    CHECK(low_cfg.scale == 50);
    CHECK(low_cfg.layout == 0);
    CHECK(low_cfg.stick_mode == 0);

    android_host::TouchPadConfig high_cfg{};
    high_cfg.opacity = kHighOutOfRange;
    high_cfg.scale = kHighOutOfRange;
    high_cfg.layout = kHighOutOfRange;
    high_cfg.stick_mode = kHighOutOfRange;
    high_cfg.Clamp();
    CHECK(high_cfg.opacity == 100);
    CHECK(high_cfg.scale == 150);
    CHECK(high_cfg.layout == 2);
    CHECK(high_cfg.stick_mode == 2);

    constexpr core::u32 kThreeActivePointers = 0b1011u;
    android_host::TouchLifecycleState state{};
    state.active_pointer_mask = kThreeActivePointers;
    state.ReleaseAllTouches();
    CHECK(state.active_pointer_mask == 0u);

    state.active_pointer_mask = kThreeActivePointers;
    state.OnPause();
    CHECK(state.paused);
    CHECK(state.active_pointer_mask == 0u);

    state.OnAudioFocusLost();
    CHECK(state.audio_interrupted);
    state.OnLowMemory();
    CHECK(state.low_memory_trimmed);

    state.OnAudioFocusGained();
    CHECK_FALSE(state.audio_interrupted);

    state.active_pointer_mask = kThreeActivePointers;
    state.OnResume();
    CHECK_FALSE(state.paused);
    CHECK_FALSE(state.low_memory_trimmed);
    CHECK(state.active_pointer_mask == 0u);
}

} // namespace
