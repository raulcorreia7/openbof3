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

} // namespace
