#include "compat/bus/console.h"
#include "compat/psyq/kernel.h"
#include "compat/psyq/libgte.h"
#include "compat/psyq/libpress.h"
#include "compat/psyq/libsnd.h"
#include "compat/psyq/libspu.h"

#include <array>
#include <cstdint>
#include <doctest/doctest.h>
#include <type_traits>

extern "C" void psyz_WaitEvent(int32_t event);

static_assert(std::is_same_v<decltype(&VectorNormal), int32_t (*)(VECTOR*, VECTOR*)>);
static_assert(std::is_same_v<decltype(&WaitEvent), int32_t (*)(int32_t)>);
static_assert(std::is_same_v<decltype(&psyz_WaitEvent), void (*)(int32_t)>);
static_assert(std::is_same_v<decltype(&ReadRotMatrix), MATRIX* (*)(MATRIX*)>);
static_assert(std::is_same_v<decltype(&ReadLightMatrix), MATRIX* (*)(MATRIX*)>);
static_assert(std::is_same_v<decltype(&ReadColorMatrix), MATRIX* (*)(MATRIX*)>);
static_assert(std::is_same_v<decltype(&OuterProduct0), VECTOR* (*)(VECTOR*, VECTOR*, VECTOR*)>);
static_assert(std::is_same_v<decltype(&OuterProduct12), VECTOR* (*)(VECTOR*, VECTOR*, VECTOR*)>);
static_assert(std::is_same_v<decltype(&SpuSetVoiceStartAddr), void (*)(int, psx_ulong_t)>);
static_assert(std::is_same_v<decltype(&SsVabOpenHeadSticky), int16_t (*)(uint8_t*, int16_t, psx_ulong_t)>);
static_assert(std::is_same_v<decltype(&DecDCTinCallback), void (*(*)(void (*)(void)))(void)>);
static_assert(std::is_same_v<decltype(&DecDCToutCallback), void (*(*)(void (*)(void)))(void)>);

TEST_CASE("compat psyq VectorNormal matches VectorNormalS return sq and normalized output") {
    constexpr std::array<VECTOR, 15> kCases = {{
        {0, 0, 0, 0},
        {4096, 0, 0, 0},
        {0, 4096, 0, 0},
        {0, 0, 4096, 0},
        {3, 4, 0, 0},
        {1, 1, 1, 0},
        {100, 200, 300, 0},
        {-100, -200, -300, 0},
        {-4096, 0, 0, 0},
        {-1, 2, -3, 0},
        {1, 0, 0, 0},
        {-1, 0, 0, 0},
        {32767, 0, 0, 0},
        {-32768, 0, 0, 0},
        {32767, 32767, 32767, 0},
    }};

    for (const VECTOR& sample : kCases) {
        VECTOR in_ref = sample;
        SVECTOR out_ref{};
        const auto expected_sq = static_cast<int32_t>(VectorNormalS(&in_ref, &out_ref));

        VECTOR in_vec = sample;
        VECTOR out_vec{0, 0, 0, 0x5A5A};
        const int32_t actual_sq = VectorNormal(&in_vec, &out_vec);

        CHECK(actual_sq == expected_sq);
        CHECK(out_vec.vx == out_ref.vx);
        CHECK(out_vec.vy == out_ref.vy);
        CHECK(out_vec.vz == out_ref.vz);
        CHECK(out_vec.pad == 0x5A5A);

        // In-place aliasing (e.g. area103_13.c:148 VectorNormal(&from, &from)).
        VECTOR inplace = sample;
        inplace.pad = 0x1234;
        const int32_t inplace_sq = VectorNormal(&inplace, &inplace);
        CHECK(inplace_sq == expected_sq);
        CHECK(inplace.vx == out_ref.vx);
        CHECK(inplace.vy == out_ref.vy);
        CHECK(inplace.vz == out_ref.vz);
        CHECK(inplace.pad == 0x1234);
    }

    // Overflowing negative boundary (-32768, -32768, -32768).
    VECTOR neg_max{-32768, -32768, -32768, 0};
    SVECTOR ref_neg{};
    const auto expected_neg_sq = static_cast<int32_t>(VectorNormalS(&neg_max, &ref_neg));
    VECTOR out_neg{};
    const int32_t actual_neg_sq = VectorNormal(&neg_max, &out_neg);
    CHECK(actual_neg_sq == expected_neg_sq);
    CHECK(out_neg.vx == ref_neg.vx);
    CHECK(out_neg.vy == ref_neg.vy);
    CHECK(out_neg.vz == ref_neg.vz);
}

TEST_CASE("compat psyq WaitEvent and psyz_WaitEvent share event kernel state") {
    psx::Console console{};
    psx::Console* prev = psx::SetActiveConsole(&console);

    const int32_t ev = OpenEvent(HwSPU, EvSpINT, EvMdNOINTR, nullptr);
    REQUIRE(ev != -1);
    CHECK(EnableEvent(ev) == 1);
    CHECK(WaitEvent(ev) == 0);

    DeliverEvent(HwSPU, EvSpINT);
    CHECK(WaitEvent(ev) == 1);
    CHECK(WaitEvent(ev) == 0);

    DeliverEvent(HwSPU, EvSpINT);
    psyz_WaitEvent(ev);
    CHECK(TestEvent(ev) == 0);

    CHECK(CloseEvent(ev) == 1);
    psx::SetActiveConsole(prev);
}
