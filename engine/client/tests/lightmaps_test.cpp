#include <engine/client/lightmaps.hpp>

#include <array>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <limits>
#include <vector>

namespace {

using namespace client;
namespace fs = std::filesystem;

// Minimal valid 1x1 RGBA8 red PNG (255, 0, 0, 255).
constexpr std::array<u8, 70> kRed1x1Png{
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
    0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
    0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

[[nodiscard]] std::vector<std::byte> ToByteVec(Span<const u8> src) {
    std::vector<std::byte> out(src.size());
    std::memcpy(out.data(), src.data(), src.size());
    return out;
}

[[nodiscard]] io::Vfs MakeVfs(std::vector<io::NamedBytes> files) {
    auto mount = io::MakeMemoryMount(std::move(files));
    REQUIRE(mount.has_value());
    io::Vfs vfs;
    (void)vfs.Add(*mount, 0);
    return vfs;
}

void WriteBytes(const fs::path& target, Span<const u8> data) {
    std::error_code ec;
    fs::create_directories(target.parent_path(), ec);
    std::ofstream out(target, std::ios::binary);
    REQUIRE(out.good());
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

TEST_CASE("lightmaps: RGBM encode/decode round-trip and non-finite HDR safety") {
    constexpr f32 kMaxRange = 6.0f;
    const Vec3 input{1.5f, 0.75f, 3.25f};
    const auto encoded = EncodeRgbm(input, kMaxRange);
    const Vec3 decoded = DecodeRgbm(encoded[0], encoded[1], encoded[2], encoded[3], kMaxRange);
    CHECK(decoded.x == doctest::Approx(input.x).epsilon(0.03f));
    CHECK(decoded.y == doctest::Approx(input.y).epsilon(0.03f));
    CHECK(decoded.z == doctest::Approx(input.z).epsilon(0.03f));

    const Vec3 black = DecodeRgbm(0u, 0u, 0u, 0u, kMaxRange);
    CHECK(black == Vec3{0.0f});

    constexpr f32 kNan = std::numeric_limits<f32>::quiet_NaN();
    constexpr f32 kInf = std::numeric_limits<f32>::infinity();
    const Vec3 clean = DecodeHdrLinear(Vec3{kNan, -2.0f, kInf}, 2.0f);
    CHECK(clean == Vec3{0.0f});
    const auto clamped = EncodeRgbm(Vec3{100.0f, -1.0f, kNan}, kMaxRange);
    const Vec3 clamped_dec = DecodeRgbm(clamped[0], clamped[1], clamped[2], clamped[3], kMaxRange);
    CHECK(clamped_dec.x == doctest::Approx(kMaxRange).epsilon(0.05f));
    CHECK(clamped_dec.y == doctest::Approx(0.0f));
    CHECK(clamped_dec.z == doctest::Approx(0.0f));
}

TEST_CASE("lightmaps: sidecar resolution honors dev override precedence and case-insensitive VFS lookup") {
    const auto png = ToByteVec(kRed1x1Png);
    const io::Vfs vfs = MakeVfs({
        {"maps/town_lm.png", png},
        {"maps/town_lmdir.png", png},
    });

    const auto vfs_paths = ResolveLightmapPaths(vfs, "Maps/Town.scene");
    REQUIRE(vfs_paths.diffuse_path.has_value());
    REQUIRE(vfs_paths.directional_path.has_value());
    CHECK(*vfs_paths.diffuse_path == "maps/town_lm.png");
    CHECK(*vfs_paths.directional_path == "maps/town_lmdir.png");
    CHECK_FALSE(vfs_paths.diffuse_from_dev);
    CHECK_FALSE(vfs_paths.directional_from_dev);

    const fixtures::TemporaryDirectory tmp;
    WriteBytes(tmp.Path() / "maps" / "town_lm.png", kRed1x1Png);
    const Str dev_dir = tmp.Path().string();

    const auto dev_paths = ResolveLightmapPaths(vfs, "maps/town.scene", dev_dir);
    REQUIRE(dev_paths.diffuse_path.has_value());
    CHECK(dev_paths.diffuse_from_dev);
    REQUIRE(dev_paths.directional_path.has_value());
    CHECK_FALSE(dev_paths.directional_from_dev);
    CHECK(*dev_paths.directional_path == "maps/town_lmdir.png");

    const auto missing = ResolveLightmapPaths(vfs, "../escape.scene");
    CHECK_FALSE(missing.diffuse_path.has_value());
    CHECK_FALSE(missing.directional_path.has_value());
}

TEST_CASE("lightmaps: Load decodes PNG sidecars from VFS and rejects corrupt or oversized data") {
    const auto png = ToByteVec(kRed1x1Png);
    const std::vector<std::byte> junk{std::byte{'b'}, std::byte{'a'}, std::byte{'d'}};
    const io::Vfs vfs = MakeVfs({
        {"lightmaps/hall_lm.png", png},
        {"lightmaps/hall_lmdir.png", png},
        {"lightmaps/nodir_lm.png", png},
        {"lightmaps/corrupt_lm.png", junk},
    });

    const auto loaded = LightmapSet::Load(vfs, "lightmaps/hall.map");
    REQUIRE(loaded.has_value());
    CHECK(loaded->IsValid());
    CHECK(loaded->Desc().has_directional);
    CHECK(loaded->ResolvedDiffusePath() == "lightmaps/hall_lm.png");
    CHECK(loaded->ResolvedDirectionalPath() == "lightmaps/hall_lmdir.png");
    const Vec3 sample = loaded->SampleDiffuse(Vec2{0.5f, 0.5f});
    CHECK(sample.x == doctest::Approx(kDefaultRgbmMaxRange).epsilon(0.05f));
    CHECK(sample.y == doctest::Approx(0.0f));

    const auto nodir = LightmapSet::Load(vfs, "lightmaps/nodir.map");
    REQUIRE(nodir.has_value());
    CHECK_FALSE(nodir->Desc().has_directional);

    CHECK_FALSE(LightmapSet::Load(vfs, "lightmaps/corrupt.map").has_value());
    CHECK_FALSE(LightmapSet::Load(vfs, "lightmaps/hall.map", {}, kDefaultRgbmMaxRange, 10u).has_value());
}

TEST_CASE("lightmaps: directional normal modulation and runtime day-night blend factor") {
    LightmapDesc desc{};
    desc.id = "test_dir";
    desc.width = 2u;
    desc.height = 1u;
    desc.rgbm_max_range = 6.0f;

    const std::vector<Vec3> hdr{
        Vec3{1.0f, 1.0f, 1.0f},
        Vec3{1.0f, 1.0f, 1.0f},
    };
    // Dominant direction (+Y => RGB 128, 255, 128), full directionality (alpha 255).
    const std::vector<u8> dir{
        128u, 255u, 128u, 255u, 128u, 255u, 128u, 255u,
    };

    auto set = LightmapSet::FromHdrBuffers(desc, hdr, dir);
    REQUIRE(set.has_value());
    CHECK(set->Desc().has_directional);

    const Vec3 aligned = set->SampleDirectional(Vec2{0.5f, 0.5f}, Vec3{0.0f, 1.0f, 0.0f});
    const Vec3 perp = set->SampleDirectional(Vec2{0.5f, 0.5f}, Vec3{1.0f, 0.0f, 0.0f});
    const Vec3 opposite = set->SampleDirectional(Vec2{0.5f, 0.5f}, Vec3{0.0f, -1.0f, 0.0f});
    CHECK(aligned.x > perp.x);
    CHECK(perp.x > opposite.x);

    const Vec3 dynamic_sky{0.2f, 0.4f, 0.8f};
    set->SetBlendFactor(0.0f);
    CHECK(set->BlendFactor() == doctest::Approx(0.0f));
    const Vec3 only_sky = set->EvaluateBlendedIrradiance(Vec2{0.5f, 0.5f}, Vec3{0.0f, 1.0f, 0.0f}, dynamic_sky);
    CHECK(only_sky.x == doctest::Approx(dynamic_sky.x));
    CHECK(only_sky.y == doctest::Approx(dynamic_sky.y));
    CHECK(only_sky.z == doctest::Approx(dynamic_sky.z));

    set->SetBlendFactor(1.0f);
    const Vec3 only_lm = set->EvaluateBlendedIrradiance(Vec2{0.5f, 0.5f}, Vec3{0.0f, 1.0f, 0.0f}, dynamic_sky);
    CHECK(only_lm.x == doctest::Approx(aligned.x));

    set->SetBlendFactor(0.5f);
    const Vec3 half_blend = set->EvaluateBlendedIrradiance(Vec2{0.5f, 0.5f}, Vec3{0.0f, 1.0f, 0.0f}, dynamic_sky);
    CHECK(half_blend.x == doctest::Approx(0.5f * (dynamic_sky.x + aligned.x)));

    set->SetBlendFactor(std::numeric_limits<f32>::quiet_NaN());
    CHECK(set->BlendFactor() == 0.0f);
    set->SetBlendFactor(5.0f);
    CHECK(set->BlendFactor() == 1.0f);
}

} // namespace
