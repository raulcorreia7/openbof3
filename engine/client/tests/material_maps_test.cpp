#include <engine/base/io/vfs/mount.hpp>
#include <engine/base/paths/utf8.hpp>
#include <engine/client/material_maps.hpp>

#include <array>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <vector>

namespace {

using namespace client;

namespace fs = std::filesystem;

constexpr std::array<u8, 70> kRed1x1Png{
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
    0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
    0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

[[nodiscard]] std::vector<core::byte> ToByteVec(Span<const u8> src) {
    std::vector<core::byte> out(src.size());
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

} // namespace

TEST_CASE("material_maps resolves dev override, VFS sidecars, roughness fallback, and neutral defaults") {
    const auto png = ToByteVec(kRed1x1Png);
    const io::Vfs vfs = MakeVfs({
        {"textures/hero.png", png},
        {"textures/hero_n.png", png},
        {"textures/hero_e.png", png},
        {"textures/hero_orm.png", png},
        {"textures/wall.png", png},
        {"textures/wall_r.png", png},
    });

    const MaterialMaps hero = ResolveMaterialMaps(&vfs, {}, "Textures/Hero.PNG");
    CHECK_FALSE(hero.normal.is_fallback);
    CHECK(hero.normal.path == "textures/hero_n.png");
    CHECK_FALSE(hero.emissive.is_fallback);
    CHECK(hero.emissive.path == "textures/hero_e.png");
    CHECK_FALSE(hero.orm.is_fallback);
    CHECK(hero.orm.path == "textures/hero_orm.png");
    CHECK_FALSE(hero.roughness.is_fallback);
    CHECK(hero.roughness.path == "textures/hero_orm.png");

    const MaterialMaps wall = ResolveMaterialMaps(&vfs, {}, "textures/wall.png");
    CHECK(wall.normal.is_fallback);
    CHECK(wall.emissive.is_fallback);
    CHECK(wall.orm.is_fallback);
    CHECK_FALSE(wall.roughness.is_fallback);
    CHECK(wall.roughness.path == "textures/wall_r.png");

    // Dev override wins over VFS.
    const fixtures::TemporaryDirectory tmp;
    WriteBytes(tmp.Path() / "textures/hero_n.png", kRed1x1Png);
    const Str dev_root = core::PathToUtf8(tmp.Path());
    const MaterialMapSlot overridden = ResolveMaterialMap(&vfs, dev_root, "textures/hero.png", MaterialMapKind::Normal);
    CHECK_FALSE(overridden.is_fallback);
    CHECK(overridden.from_dev_override);

    const MaterialMaps missing = ResolveMaterialMaps(&vfs, dev_root, "textures/missing.png");
    CHECK(missing.normal.is_fallback);
    CHECK(missing.emissive.is_fallback);
    CHECK(missing.orm.is_fallback);
    CHECK(missing.roughness.is_fallback);
}

TEST_CASE("material_maps decodes neutral fallbacks, tangent normals, ORM, roughness, and GGX NDF") {
    const auto n_rgba = NeutralFallbackRgba(MaterialMapKind::Normal);
    const Vec3 flat = DecodeTangentNormal(n_rgba[0], n_rgba[1], n_rgba[2]);
    CHECK(flat.z > 0.99f);
    CHECK(std::abs(flat.x) < 0.02f);
    CHECK(std::abs(flat.y) < 0.02f);

    const auto e_rgba = NeutralFallbackRgba(MaterialMapKind::Emissive);
    CHECK(e_rgba[0] == 0u);
    CHECK(e_rgba[1] == 0u);
    CHECK(e_rgba[2] == 0u);
    CHECK(e_rgba[3] == 255u);

    const auto orm_rgba = NeutralFallbackRgba(MaterialMapKind::Orm);
    const Vec3 orm = DecodeOrm(orm_rgba[0], orm_rgba[1], orm_rgba[2]);
    CHECK(orm.x == doctest::Approx(1.0f));
    CHECK(orm.y == doctest::Approx(0.65f).epsilon(0.01f));
    CHECK(orm.z == doctest::Approx(0.0f));

    CHECK(DecodeRoughness(0u) == doctest::Approx(0.04f));
    CHECK(DecodeRoughness(kNeutralOrmRoughnessByte) == doctest::Approx(0.65f).epsilon(0.01f));
    CHECK(DecodeRoughness(255u) == doctest::Approx(1.0f));

    // Smooth surface produces much sharper specular peak than rough surface.
    const f32 smooth_peak = EvaluateGgxNdf(1.0f, 0.1f);
    const f32 rough_peak = EvaluateGgxNdf(1.0f, 0.65f);
    CHECK(smooth_peak > rough_peak * 10.0f);
    CHECK(MaterialMapKindName(MaterialMapKind::Roughness) == "roughness");
}

TEST_CASE("material_maps loads PNG from VFS or dev override and falls back on missing or corrupt files") {
    const auto png = ToByteVec(kRed1x1Png);
    const std::vector<core::byte> junk{core::byte{'b'}, core::byte{'a'}, core::byte{'d'}};
    const io::Vfs vfs = MakeVfs({
        {"sprites/lantern_e.png", png},
        {"sprites/corrupt_n.png", junk},
    });

    const MaterialMapImage loaded =
        LoadMaterialMapOrFallback(&vfs, {}, "sprites/lantern.png", MaterialMapKind::Emissive);
    CHECK_FALSE(loaded.is_fallback);
    CHECK_FALSE(loaded.from_dev_override);
    CHECK(loaded.width == 1u);
    CHECK(loaded.height == 1u);
    REQUIRE(loaded.rgba.size() == 4u);
    CHECK(loaded.rgba[0] == 255u);

    const MaterialMapImage corrupt =
        LoadMaterialMapOrFallback(&vfs, {}, "sprites/corrupt.png", MaterialMapKind::Normal);
    CHECK(corrupt.is_fallback);
    REQUIRE(corrupt.rgba.size() == 4u);
    CHECK(corrupt.rgba[2] == 255u);

    const fixtures::TemporaryDirectory tmp;
    WriteBytes(tmp.Path() / "sprites/lantern_r.png", kRed1x1Png);
    const Str dev_root = core::PathToUtf8(tmp.Path());
    const MaterialMapImage dev_r =
        LoadMaterialMapOrFallback(&vfs, dev_root, "sprites/lantern.png", MaterialMapKind::Roughness);
    CHECK_FALSE(dev_r.is_fallback);
    CHECK(dev_r.from_dev_override);
}
