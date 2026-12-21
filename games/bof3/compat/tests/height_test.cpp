#include <bof3/compat/cell.hpp>
#include <bof3/compat/height.hpp>

#include <array>
#include <cstdint>
#include <cstdio>
#include <utility>

#ifdef COMPAT_NATIVE_HEIGHT
struct NativeHeightStep {
    std::int16_t height;
    std::uint8_t is_step;
    std::uint8_t too_high;
};
extern "C" {
int compat_check_walk(void);
bool compat_check_terrain(void);
std::int16_t compat_height_sample(unsigned width, unsigned height, const std::int8_t* corners,
                                  const std::int8_t* heights, std::int32_t x, std::int32_t y, int offset_enabled);
NativeHeightStep compat_height_step(unsigned width, unsigned height, const std::int8_t* corners,
                                    const std::int8_t* heights, std::int32_t x, std::int32_t y, std::uint8_t mode,
                                    int offset_enabled);
std::uint8_t compat_ladder_facing(std::uint8_t code, std::uint8_t facing);
}
#endif

bool check_height_and_ladders() {
    using namespace bof3::compat;

    // 4x4 grid mixing flat floor, smooth ramp, cliff step (h=48 -> h=24 like AREA015),
    // and split-layer bridge with non-zero per-cell height offsets.
    constexpr unsigned w = 4;
    constexpr unsigned h = 4;
    constexpr std::array<std::array<std::int8_t, 4>, w * h> corners{{
        {{0, 0, 0, 0}},
        {{0, 2, 0, 2}},
        {{2, 4, 2, 4}},
        {{4, 4, 4, 4}},
        {{0, 0, 2, 2}},
        {{0, 2, 2, 4}},
        {{24, 24, 24, 24}},
        {{48, 48, 48, 48}},
        {{10, 10, 10, 10}},
        {{12, 12, 12, 12}},
        {{21, 20, 21, 20}},
        {{10, 11, 10, 11}},
        {{-4, -2, -4, -2}},
        {{-2, 0, -2, 0}},
        {{48, 48, 48, 48}},
        {{24, 24, 24, 24}},
    }};
    constexpr std::array<std::int8_t, w * h> heights{
        0, 0, 4, 4, 0, 2, 0, -4, 0, 0, 6, 0, 0, 0, 0, 0,
    };

    // Smoke checks on flat floor, smooth ramp, and AREA015-style 24-unit ledge cliff.
    const auto flat = sample_area_step_height(w, h, corners, heights, 0x00008000, 0x00000000, 3, false);
    if (flat.is_step || flat.too_high()) return false;
    const auto small_step = sample_area_step_height(w, h, corners, heights, 0x00008000, 0x00020000, 3, false);
    // (10+10)-(12+12) = -4 -> abs*16 = 64 == 0x40 (threshold is strictly > 0x40).
    if (!small_step.is_step || small_step.height != 64 || small_step.too_high()) return false;
    const auto cliff = sample_area_step_height(w, h, corners, heights, 0x00028000, 0x00010000, 3, false);
    if (!cliff.is_step || cliff.height != 768 || !cliff.too_high()) return false;

    // Ladder facing checks (all 256 cell codes x 8 facings).
    for (unsigned code = 0; code < 256u; ++code) {
        for (unsigned dir = 0; dir < 8u; ++dir) {
            const bool actual = ladder_accepts_facing(static_cast<std::uint8_t>(code), static_cast<std::uint8_t>(dir));
            bool expected = false;
            if ((code & 0xf0u) == 0xb0u) {
                const auto lo = code & 0x0fu;
                expected = (lo < 6u && lo == dir) || (lo == 8u && (dir == 3u || dir == 5u));
            }
            if (actual != expected) {
                std::fprintf(stderr, "Ladder mismatch code=0x%02x dir=%u\n", code, dir);
                return false;
            }
#ifdef COMPAT_NATIVE_HEIGHT
            const bool native =
                compat_ladder_facing(static_cast<std::uint8_t>(code), static_cast<std::uint8_t>(dir)) != 0;
            if (actual != native) {
                std::fprintf(stderr, "Native ladder mismatch code=0x%02x dir=%u\n", code, dir);
                return false;
            }
#endif
        }
    }

#ifdef COMPAT_NATIVE_HEIGHT
    const auto* raw_corners = corners[0].data();
    // Compare every interior, horizontal edge, vertical edge, 4-cell corner, and out-of-bounds
    // coordinate against verbatim Area_HeightSample, Area_HeightGet, and Area_IsStepTooHighAt.
    for (int offset_enabled = 0; offset_enabled <= 1; ++offset_enabled) {
        for (int gy = -1; gy <= static_cast<int>(h) * 2; ++gy) {
            for (int gx = -1; gx <= static_cast<int>(w) * 2; ++gx) {
                // Skip out-of-bounds right/bottom half-cell neighbors where retail C reads past the row.
                const int cx = gx < 0 ? -1 : gx / 2;
                const int cy = gy < 0 ? -1 : gy / 2;
                if (cx >= 0 && cy >= 0 && std::cmp_less(cx, w) && std::cmp_less(cy, h)) {
                    if ((gx & 1) && cx + 1 >= static_cast<int>(w)) continue;
                    if ((gy & 1) && cy + 1 >= static_cast<int>(h)) continue;
                }
                const std::int32_t fx = gx * 0x8000;
                const std::int32_t fy = gy * 0x8000;
                const auto portable_h = sample_area_height(w, h, corners, heights, fx, fy, offset_enabled != 0);
                const auto native_h = compat_height_sample(w, h, raw_corners, heights.data(), fx, fy, offset_enabled);
                if (portable_h != native_h) {
                    std::fprintf(stderr, "HeightSample mismatch (%d,%d) off=%d: portable=%d native=%d\n", gx, gy,
                                 offset_enabled, portable_h, native_h);
                    return false;
                }
                for (std::uint8_t mode = 0; mode < 8u; ++mode) {
                    const auto portable_s =
                        sample_area_step_height(w, h, corners, heights, fx, fy, mode, offset_enabled != 0);
                    const auto native_s =
                        compat_height_step(w, h, raw_corners, heights.data(), fx, fy, mode, offset_enabled);
                    if (portable_s.height != native_s.height || portable_s.is_step != (native_s.is_step != 0) ||
                        portable_s.too_high() != (native_s.too_high != 0)) {
                        std::fprintf(
                            stderr,
                            "HeightGet mismatch (%d,%d) mode=%u off=%d: portable=(%d,%d,%d) native=(%d,%u,%u)\n", gx,
                            gy, mode, offset_enabled, portable_s.height, portable_s.is_step, portable_s.too_high(),
                            native_s.height, native_s.is_step, native_s.too_high);
                        return false;
                    }
                }
            }
        }
    }
    if (!compat_check_terrain() || !compat_check_walk()) return false;
    std::puts("Matched native Area_HeightSample, Area_HeightGet, Area_IsStepTooHighAt, and Party_IsLedgeFacingMatch");
#endif
    return true;
}
