#include <bof3/movement_step.hpp>

#include <algorithm>
#include <cstdint>
#include <doctest/doctest.h>

namespace {

using namespace bof3;

MovementStep::Surface reference_surface(const MovementStep::SurfaceInput& in) noexcept {
    MovementStep::Surface out{};
    out.pos_z = in.pos_z;
    out.mirror = static_cast<std::uint8_t>(in.flags & 1u);
    if (in.vel_z < 0 && in.height > in.pos_z) {
        out.clamped = true;
        out.pos_z = in.height;
        if ((in.flags & 2u) != 0) {
            out.stop = true;
            return out;
        }
    }
    if (in.vel_z <= 0 && in.start_vel_z >= 0 && in.landing_script != 0xFFu) {
        out.landing = true;
        if (in.mode != 6u) out.set_mirror = true;
    }
    return out;
}

TEST_CASE("MovementStep init setup matches pinned route scaling and zero-scale guard") {
    MovementStep rules{};
    REQUIRE(rules.valid());

    const MovementStep::InitSetup expected[] = {
        {false, 0, 0, 0, 0, 0},       {true, 0, 4, 3, 16, 0x123400}, {true, 0, 128, 127, 2, -256},
        {true, 0, 0, 0, 4, 0x7FFF00}, {true, 0, 1, 0, 0, -8388608},
    };
    const std::uint8_t sizes[] = {0, 1, 8, 4, 255};
    const std::int8_t dx[] = {1, 3, -128, 0, 1};
    const std::int8_t dy[] = {2, -4, 127, 0, 0};
    const std::int16_t vz[] = {0, 0x1234, -1, 0x7FFF, -32768};
    for (std::size_t i = 0; i < 5; ++i) {
        CHECK(rules.init(sizes[i], dx[i], dy[i], vz[i]) == expected[i]);
    }
    CHECK(rules.init(0, 120, -120, 0x1234) == MovementStep::InitSetup{});

    // Every direction byte pair keeps the larger unsigned magnitude as span.
    for (int x = -128; x <= 127; ++x) {
        for (int y = -128; y <= 127; ++y) {
            const auto setup = rules.init(16, static_cast<std::int8_t>(x), static_cast<std::int8_t>(y), 0);
            const auto span = static_cast<std::uint8_t>(std::max(x < 0 ? -x : x, y < 0 ? -y : y));
            CHECK(setup.active);
            CHECK(setup.timer == 0);
            CHECK(setup.span == span);
            CHECK(setup.param == static_cast<std::uint8_t>(span ? span - 1u : 0u));
            CHECK(setup.counter == 1);
            CHECK(setup.vel_z == 0);
        }
    }
}

TEST_CASE("MovementStep owner routing selects only the camera owner byte") {
    MovementStep rules{};
    for (unsigned owner = 0; owner < 512; ++owner) {
        CHECK(rules.camera_owner(owner) == ((owner & 0xFFu) == 2u));
    }
}

TEST_CASE("MovementStep init velocity matches retail division and zero-span boundary") {
    MovementStep rules{};
    const MovementStep::Velocity cases[] = {
        {0, 0}, {2048, 0}, {-6144, 8192}, {-5461, 5461}, {16256, -16384},
    };
    CHECK(rules.init_velocity(3, 4, 1, 0) == cases[0]);
    CHECK(rules.init_velocity(1, 0, 16, 1) == cases[1]);
    CHECK(rules.init_velocity(-3, 4, 4, 4) == cases[2]);
    CHECK(rules.init_velocity(-1, 1, 3, 2) == cases[3]);
    CHECK(rules.init_velocity(127, -128, 2, 128) == cases[4]);

    for (int x = -128; x <= 127; ++x) {
        for (int y = -128; y <= 127; ++y) {
            const auto result = rules.init_velocity(static_cast<std::int8_t>(x), static_cast<std::int8_t>(y), 3, 2);
            CHECK(result.x == static_cast<std::int32_t>(x) * 0x8000 / 6);
            CHECK(result.y == static_cast<std::int32_t>(y) * 0x8000 / 6);
        }
    }
}

TEST_CASE("MovementStep init camera publishes scroll offsets with 32-bit wrap") {
    MovementStep rules{};
    const auto first = rules.init_camera(16, 1, -1, 0, 0);
    CHECK(first == MovementStep::Camera{128, 0, 32768, -32768});

    const auto second = rules.init_camera(255, 1, -1, 0x7FFF8000, -0x7FFF8000);
    CHECK(second == MovementStep::Camera{2040, 0, INT32_MIN, INT32_MIN});
}

TEST_CASE("MovementStep advance integrates planar, z and speed boundaries") {
    MovementStep rules{};
    const MovementStep::StepInput inputs[] = {
        {100, -50, 10, 7, -3, 0, 1, 0},
        {0x7FFFFFFF, -1, 32767, 1, -1, 256, 0, 0},
        {0, 0, 10, 0, 0, -1, 5, 1},
        {0, 0, 0, 0, 0, INT32_MAX, 1, 1},
    };
    const MovementStep::Advance expected[] = {
        {107, -53, 10, 0, 0},
        {INT32_MIN, -2, -32768, 255, 256},
        {0, 0, 9, 4, 0},
        {0, 0, -1, 0, INT32_MIN},
    };
    for (std::size_t i = 0; i < 4; ++i) {
        const auto got = rules.advance(inputs[i]);
        CHECK(got == expected[i]);
    }

    const auto shifted = rules.advance({0, 0, 0, 0, 0, INT32_MIN, 0, 0});
    CHECK(shifted == MovementStep::Advance{0, 0, 0, 255, INT32_MIN});
}

TEST_CASE("MovementStep surface handles clamp, stop, landing, mode 6 and mirror order") {
    MovementStep rules{};
    const MovementStep::SurfaceInput inputs[] = {
        {1, 100, 0, 1, 0, 0, 0},       {0, 100, 0, 0, 5, 1, 3},    {-1, 100, 50, 10, 5, 0, 3},
        {-1, 100, 50, 10, 5, 2, 3},    {-1, 100, 50, 10, 5, 3, 6}, {-1, 100, 50, 10, 5, 1, 6},
        {-1, 100, 50, 10, 0xFF, 1, 3}, {-1, 100, 50, -1, 5, 1, 3}, {-1, 50, 50, 10, 5, 0, 3},
    };
    const MovementStep::Surface expected[] = {
        {0, false, false, false, false, 0},  {0, false, false, true, true, 1},    {100, true, false, true, true, 0},
        {100, true, true, false, false, 0},  {100, true, true, false, false, 1},  {100, true, false, true, false, 1},
        {100, true, false, false, false, 1}, {100, true, false, false, false, 1}, {50, false, false, true, true, 0},
    };
    for (std::size_t i = 0; i < 9; ++i) {
        const auto got = rules.surface(inputs[i]);
        CHECK(got == expected[i]);
        CHECK(got == reference_surface(inputs[i]));
    }

    for (unsigned flags = 0; flags < 4; ++flags) {
        for (unsigned mode = 0; mode < 8; ++mode) {
            for (std::uint8_t script : {std::uint8_t{0xFFu}, std::uint8_t{0u}, std::uint8_t{5u}}) {
                for (std::int32_t vel_z : {-1, 0, 1}) {
                    for (std::int32_t start : {-1, 0, 1}) {
                        for (std::int16_t height : {std::int16_t{49}, std::int16_t{50}, std::int16_t{51}}) {
                            const MovementStep::SurfaceInput in{vel_z,
                                                                height,
                                                                50,
                                                                start,
                                                                script,
                                                                static_cast<std::uint8_t>(flags),
                                                                static_cast<std::uint8_t>(mode)};
                            CHECK(rules.surface(in) == reference_surface(in));
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("MovementStep refresh and restart match counter exhaustion rules") {
    MovementStep rules{};
    for (unsigned counter = 0; counter < 256; ++counter) {
        for (unsigned param = 0; param < 256; ++param) {
            const auto ended = param != 0 ? MovementStep::Refresh::Restart : MovementStep::Refresh::Finish;
            const auto expected = counter != 0 ? MovementStep::Refresh::None : ended;
            CHECK(rules.refresh(static_cast<std::uint8_t>(counter), static_cast<std::uint8_t>(param)) == expected);
        }
    }
    for (unsigned scale = 1; scale < 256; ++scale) {
        for (unsigned param : {0u, 1u, 127u, 255u}) {
            const auto restart = rules.restart(static_cast<std::uint8_t>(param), static_cast<std::uint8_t>(scale));
            CHECK(restart.counter == 16u / scale);
            CHECK(restart.param == static_cast<std::uint8_t>(param - 1u));
        }
    }
}

TEST_CASE("MovementStep swaps every decision independently") {
    MovementStep custom{};
    custom.init = [](std::uint8_t size, std::int8_t, std::int8_t, std::int16_t) noexcept {
        return MovementStep::InitSetup{size != 0, 7, 8, 9, 10, 11};
    };
    custom.camera_owner = [](unsigned) noexcept { return true; };
    custom.init_velocity = [](std::int8_t, std::int8_t, std::uint8_t, std::uint8_t) noexcept {
        return MovementStep::Velocity{12, 13};
    };
    custom.init_camera = [](std::uint8_t, std::int8_t, std::int8_t, std::int32_t, std::int32_t) noexcept {
        return MovementStep::Camera{14, 15, 16, 17};
    };
    custom.advance = [](MovementStep::StepInput) noexcept { return MovementStep::Advance{18, 19, 20, 21, 22}; };
    custom.surface = [](MovementStep::SurfaceInput) noexcept {
        return MovementStep::Surface{23, true, false, true, false, 31};
    };
    custom.refresh = [](std::uint8_t, std::uint8_t) noexcept { return MovementStep::Refresh::Finish; };
    custom.restart = [](std::uint8_t, std::uint8_t) noexcept { return MovementStep::Restart{29, 30}; };
    CHECK(custom.valid());

    const MovementStep vanilla{};
    CHECK(custom.init(1, 0, 0, 0) == MovementStep::InitSetup{true, 7, 8, 9, 10, 11});
    CHECK(custom.camera_owner(0));
    CHECK_FALSE(vanilla.camera_owner(0));
    CHECK(custom.init_velocity(0, 0, 1, 1) == MovementStep::Velocity{12, 13});
    CHECK(custom.init_camera(1, 0, 0, 0, 0) == MovementStep::Camera{14, 15, 16, 17});
    CHECK(custom.advance({}) == MovementStep::Advance{18, 19, 20, 21, 22});
    CHECK(custom.surface({}) == MovementStep::Surface{23, true, false, true, false, 31});
    CHECK(custom.refresh(1, 1) == MovementStep::Refresh::Finish);
    CHECK(custom.restart(0, 1) == MovementStep::Restart{29, 30});

    MovementStep invalid{};
    invalid.init = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = MovementStep{};
    invalid.camera_owner = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = MovementStep{};
    invalid.init_velocity = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = MovementStep{};
    invalid.init_camera = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = MovementStep{};
    invalid.advance = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = MovementStep{};
    invalid.surface = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = MovementStep{};
    invalid.refresh = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = MovementStep{};
    invalid.restart = nullptr;
    CHECK_FALSE(invalid.valid());
}

} // namespace
