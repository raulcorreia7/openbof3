#include <engine/client/pixel_aa.hpp>

#include <cmath>
#include <doctest/doctest.h>

namespace {

using namespace client;

} // namespace

TEST_CASE("pixel_aa bypasses to nearest on exact integer scale and smooths fractional scale") {
    const PixelAaConfig cfg{PixelAaMode::SubpixelSharp, 1.5f, 1.0f, 0.0f, true};

    // 320 -> 960 is an exact 3x integer scale -> bypass to nearest.
    const PixelAaKernelParams int_params = ComputePixelAaParams(cfg, 320.0f, 960.0f);
    CHECK(int_params.bypass_to_nearest);
    const auto nearest_w = ComputePixelAaTapWeights(0.25f, int_params);
    CHECK(nearest_w[0] == doctest::Approx(1.0f));
    CHECK(nearest_w[1] == doctest::Approx(0.0f));

    // 320 -> 800 is a fractional 2.5x scale -> active subpixel-sharp AA.
    const PixelAaKernelParams frac_params = ComputePixelAaParams(cfg, 320.0f, 800.0f);
    CHECK_FALSE(frac_params.bypass_to_nearest);
    const auto aa_w = ComputePixelAaTapWeights(0.5f, frac_params);
    CHECK(aa_w[0] + aa_w[1] == doctest::Approx(1.0f));
    CHECK(aa_w[0] == doctest::Approx(0.5f));

    const f32 sample = SamplePixelAaCoord(0.5f, 320.0f, frac_params);
    CHECK(std::isfinite(sample));
    CHECK(sample >= frac_params.edge_clamp_min);
    CHECK(sample <= frac_params.edge_clamp_max);

    // Non-finite UV safely clamps to 0.0f.
    CHECK(SamplePixelAaCoord(NAN, 320.0f, frac_params) == doctest::Approx(0.0f));
}
