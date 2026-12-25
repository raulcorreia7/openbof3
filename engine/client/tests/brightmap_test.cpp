#include <engine/client/brightmap.hpp>
#include <engine/client/frame_graph.hpp>

#if defined(ENGINE_HAS_SLANG) && defined(ENGINE_HAS_NEXTGEN_FX)
  #include <engine/client/advanced_render.hpp>
#endif

#include <array>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <limits>
#include <vector>

namespace {

using namespace client;

// Minimal valid 1x1 RGBA8 red PNG (255, 0, 0, 255).
constexpr std::array<u8, 70> kRed1x1Png{
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
    0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
    0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

[[nodiscard]] std::vector<std::byte> ToByteVec(Span<const u8> src) {
    std::vector<std::byte> out(src.size());
    if (!src.empty()) {
        std::memcpy(out.data(), src.data(), src.size());
    }
    return out;
}

[[nodiscard]] io::Vfs MakeVfs(std::vector<io::NamedBytes> files) {
    auto mount = io::MakeMemoryMount(std::move(files));
    REQUIRE(mount.has_value());
    io::Vfs vfs;
    (void)vfs.Add(*mount, 0);
    return vfs;
}

[[nodiscard]] bool FiniteInUnitRange(Vec3 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && v.x >= 0.0f && v.x <= 1.0f &&
           v.y >= 0.0f && v.y <= 1.0f && v.z >= 0.0f && v.z <= 1.0f;
}

TEST_CASE("brightmap: resolve_brightmap_path priority, directory preservation, and case-insensitive match") {
    const auto png = ToByteVec(kRed1x1Png);

    // All three suffixes present: _e.png wins.
    {
        const io::Vfs vfs = MakeVfs({
            {"textures/chars/hero.png", png},
            {"textures/chars/hero_emissive.png", png},
            {"textures/chars/hero_brightmap.png", png},
            {"textures/chars/hero_e.png", png},
        });
        const auto hit = ResolveBrightmapPath(vfs, "Textures/Chars/Hero.PNG");
        REQUIRE(hit.has_value());
        CHECK(*hit == "textures/chars/hero_e.png");
    }

    // _brightmap.png wins over _emissive.png when _e.png is absent.
    {
        const io::Vfs vfs = MakeVfs({
            {"textures/chars/hero_emissive.png", png},
            {"textures/chars/hero_brightmap.png", png},
        });
        const auto hit = ResolveBrightmapPath(vfs, "TEXTURES/CHARS/HERO.png");
        REQUIRE(hit.has_value());
        CHECK(*hit == "textures/chars/hero_brightmap.png");
    }

    // _emissive.png fallback with directory prefix preserved.
    {
        const io::Vfs vfs = MakeVfs({
            {"props/lantern_emissive.png", png},
        });
        const auto hit = ResolveBrightmapPath(vfs, "Props/Lantern.png");
        REQUIRE(hit.has_value());
        CHECK(*hit == "props/lantern_emissive.png");
    }

    // Root-level file without directory prefix.
    {
        const io::Vfs vfs = MakeVfs({
            {"spark_e.png", png},
        });
        const auto hit = ResolveBrightmapPath(vfs, "SPARK.png");
        REQUIRE(hit.has_value());
        CHECK(*hit == "spark_e.png");
    }

    // Missing companion or invalid path returns nullopt.
    {
        const io::Vfs vfs = MakeVfs({
            {"textures/plain.png", png},
        });
        CHECK_FALSE(ResolveBrightmapPath(vfs, "textures/plain.png").has_value());
        CHECK_FALSE(ResolveBrightmapPath(vfs, "../escape.png").has_value());
        CHECK_FALSE(ResolveBrightmapPath(vfs, "").has_value());
    }
}

TEST_CASE("brightmap: load_companion_brightmap decodes valid PNG and rejects invalid or oversized files") {
    const auto png = ToByteVec(kRed1x1Png);
    const std::vector<std::byte> junk{std::byte{'n'}, std::byte{'o'}, std::byte{'t'},
                                      std::byte{'p'}, std::byte{'n'}, std::byte{'g'}};

    const io::Vfs vfs = MakeVfs({
        {"sprites/torch_e.png", png},
        {"sprites/corrupt_e.png", junk},
    });

    const auto loaded = LoadCompanionBrightmap(vfs, "Sprites/Torch.PNG");
    REQUIRE(loaded.has_value());
    CHECK(loaded->width == 1u);
    CHECK(loaded->height == 1u);
    CHECK(loaded->resolved_path == "sprites/torch_e.png");
    REQUIRE(loaded->rgba.size() == 4u);
    CHECK(loaded->rgba[0] == 255u);
    CHECK(loaded->rgba[1] == 0u);
    CHECK(loaded->rgba[2] == 0u);
    CHECK(loaded->rgba[3] == 255u);

    // Oversized relative to caller budget is rejected.
    CHECK_FALSE(LoadCompanionBrightmap(vfs, "sprites/torch.png", kRed1x1Png.size() - 1u).has_value());
    CHECK_FALSE(LoadCompanionBrightmap(vfs, "sprites/torch.png", 0u).has_value());

    // Corrupt PNG bytes are rejected.
    CHECK_FALSE(LoadCompanionBrightmap(vfs, "sprites/corrupt.png").has_value());

    // Missing brightmap returns nullopt.
    CHECK_FALSE(LoadCompanionBrightmap(vfs, "sprites/missing.png").has_value());
}

TEST_CASE("brightmap: extract_emissive_tint weights by alpha and luminance and applies to material fields") {
    BrightmapImage empty{};
    CHECK(ExtractEmissiveTint(empty) == Vec3{0.0f});

    // Pixel 0: bright opaque red (255, 0, 0, 255)
    // Pixel 1: fully transparent blue (0, 0, 255, 0) -> must be ignored
    // Pixel 2: black opaque (0, 0, 0, 255) -> zero luminance weight
    BrightmapImage red_only{};
    red_only.width = 3u;
    red_only.height = 1u;
    red_only.rgba = {
        255u, 0u, 0u, 255u, 0u, 0u, 255u, 0u, 0u, 0u, 0u, 255u,
    };
    const Vec3 tint = ExtractEmissiveTint(red_only);
    CHECK(tint.x == doctest::Approx(1.0f));
    CHECK(tint.y == doctest::Approx(0.0f));
    CHECK(tint.z == doctest::Approx(0.0f));

    Vec3 emissive_color{0.0f};
    f32 emissive_intensity = 0.0f;
    ApplyBrightmapEmissive(emissive_color, emissive_intensity, red_only, 2.0f);
    CHECK(emissive_color.x == doctest::Approx(1.0f));
    CHECK(emissive_color.y == doctest::Approx(0.0f));
    CHECK(emissive_color.z == doctest::Approx(0.0f));
    CHECK(emissive_intensity == doctest::Approx(0.2126f * 2.0f));

#if defined(ENGINE_HAS_SLANG) && defined(ENGINE_HAS_NEXTGEN_FX)
    Hd2dSpriteMaterial mat{};
    ApplyBrightmapEmissive(mat, red_only, 1.5f);
    CHECK(mat.emissive_color.x == doctest::Approx(1.0f));
    CHECK(mat.emissive_intensity == doctest::Approx(0.2126f * 1.5f));
#endif
}

TEST_CASE("tonemap: agx, aces, and apply_tonemap monotonicity, clamp, non-finite safety, and HDR scaling") {
    constexpr f32 kNan = std::numeric_limits<f32>::quiet_NaN();
    constexpr f32 kInf = std::numeric_limits<f32>::infinity();

    // Non-finite and negative inputs never produce NaN, Inf, or negative values.
    for (const Vec3 bad : {Vec3{-1.0f, -5.0f, 0.0f}, Vec3{kNan, kInf, -kInf}}) {
        CHECK(FiniteInUnitRange(KhronosPbrNeutralTonemap(bad)));
        CHECK(FiniteInUnitRange(AgxTonemap(bad)));
        CHECK(FiniteInUnitRange(Aces20Tonemap(bad)));
        CHECK(
            FiniteInUnitRange(ApplyTonemap(bad, TonemapParams{TonemapOperator::Bypass, 1.0f, 203.0f, 1000.0f, false})));
        CHECK(FiniteInUnitRange(
            ApplyTonemap(bad, TonemapParams{TonemapOperator::KhronosPbrNeutral, 1.0f, 203.0f, 1000.0f, false})));
        CHECK(FiniteInUnitRange(ApplyTonemap(bad, TonemapParams{TonemapOperator::AgX, 1.0f, 203.0f, 1000.0f, false})));
        CHECK(
            FiniteInUnitRange(ApplyTonemap(bad, TonemapParams{TonemapOperator::Aces20, 1.0f, 203.0f, 1000.0f, false})));
        const Vec3 hdr_out = ApplyTonemap(bad, TonemapParams{TonemapOperator::AgX, 1.0f, 203.0f, 1000.0f, true});
        CHECK(std::isfinite(hdr_out.x));
        CHECK(std::isfinite(hdr_out.y));
        CHECK(std::isfinite(hdr_out.z));
        CHECK(hdr_out.x >= 0.0f);
        CHECK(hdr_out.y >= 0.0f);
        CHECK(hdr_out.z >= 0.0f);
    }

    // Monotonicity on neutral ramp for KhronosPbrNeutral, AgX, and ACES 2.0.
    f32 prev_pbr = -1.0f;
    f32 prev_agx = -1.0f;
    f32 prev_aces = -1.0f;
    for (const f32 v : {0.0f, 0.05f, 0.2f, 0.5f, 1.0f, 2.0f, 5.0f, 16.0f, 100.0f}) {
        const Vec3 p = KhronosPbrNeutralTonemap(Vec3{v});
        const Vec3 a = AgxTonemap(Vec3{v});
        const Vec3 c = Aces20Tonemap(Vec3{v});
        CHECK(FiniteInUnitRange(p));
        CHECK(FiniteInUnitRange(a));
        CHECK(FiniteInUnitRange(c));
        CHECK(p.x >= prev_pbr);
        CHECK(a.x >= prev_agx);
        CHECK(c.x >= prev_aces);
        prev_pbr = p.x;
        prev_agx = a.x;
        prev_aces = c.x;
    }

    // Exposure scaling and SDR clamp for Bypass operator.
    const Vec3 bypass_sdr =
        ApplyTonemap(Vec3{0.5f, 2.0f, 0.25f}, TonemapParams{TonemapOperator::Bypass, 2.0f, 203.0f, 1000.0f, false});
    CHECK(bypass_sdr.x == doctest::Approx(1.0f));
    CHECK(bypass_sdr.y == doctest::Approx(1.0f));
    CHECK(bypass_sdr.z == doctest::Approx(0.5f));

    // HDR extended-linear headroom scales above 1.0 up to max_luminance_nits / paper_white_nits.
    const f32 expected_peak = 1000.0f / 200.0f;
    const Vec3 hdr_pbr =
        ApplyTonemap(Vec3{100.0f}, TonemapParams{TonemapOperator::KhronosPbrNeutral, 1.0f, 200.0f, 1000.0f, true});
    const Vec3 hdr_agx = ApplyTonemap(Vec3{100.0f}, TonemapParams{TonemapOperator::AgX, 1.0f, 200.0f, 1000.0f, true});
    const Vec3 hdr_aces =
        ApplyTonemap(Vec3{100.0f}, TonemapParams{TonemapOperator::Aces20, 1.0f, 200.0f, 1000.0f, true});
    const Vec3 hdr_bypass =
        ApplyTonemap(Vec3{100.0f}, TonemapParams{TonemapOperator::Bypass, 1.0f, 200.0f, 1000.0f, true});
    CHECK(hdr_pbr.x > 1.0f);
    CHECK(hdr_pbr.x <= expected_peak);
    CHECK(hdr_agx.x > 1.0f);
    CHECK(hdr_agx.x <= expected_peak);
    CHECK(hdr_aces.x > 1.0f);
    CHECK(hdr_aces.x <= expected_peak);
    CHECK(hdr_bypass.x == doctest::Approx(expected_peak));

    // HDR swapchain negotiation falls back cleanly to SDR on null window.
    rhi::Device dev;
    const SwapchainHdrNegotiation neg = NegotiateSwapchainHdr(dev, nullptr, true);
    CHECK(neg.composition == rhi::SwapchainComposition::SDR);
    CHECK_FALSE(neg.hdr_extended_linear);
}

} // namespace
