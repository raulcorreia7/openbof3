#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/damage_numbers_policy.hpp>

#include <array>
#include <doctest/doctest.h>
#include <utility>

namespace {

using namespace bof3;

TEST_CASE("DamageNumbers start lays out signed panel offsets and digit count") {
    DamageNumbers rules{};
    REQUIRE(rules.Valid());

    DamageNumbers::StartInput input{};
    input.screen_x = 0x0123;
    input.screen_y = 0xF000;
    input.panel_offset_x = -4;
    input.panel_offset_y = -16;
    input.target_index = 100;
    input.mode = 0;

    const auto start = rules.start(input);
    CHECK(start.x == 0x011F);
    CHECK(start.y == -4112);
    CHECK(start.timer == 2);
    CHECK(start.count == 8);
    CHECK(start.depth == 0);
    CHECK(start.mode == 1);

    input.lower_by_nine = true;
    input.mode = 255;
    const auto lowered = rules.start(input);
    CHECK(lowered.y == -4121);
    CHECK(lowered.mode == 0);

    input.screen_x = 0xFFFE;
    input.panel_offset_x = 4;
    input.screen_y = 32767;
    input.panel_offset_y = 1;
    input.lower_by_nine = false;
    const auto wrapped = rules.start(input);
    CHECK(wrapped.x == 2);
    CHECK(wrapped.y == -32768);

    const std::array<std::pair<bof3::i32, bof3::u8>, 10> digits{{
        {0, 0},
        {1, 0},
        {9, 0},
        {10, 1},
        {99, 1},
        {100, 2},
        {999, 2},
        {1000, 2},
        {-100, 0},
        {-1, 0},
    }};
    for (const auto& [value, expected] : digits) {
        input.target_index = value;
        CHECK(rules.start(input).timer == expected);
    }
}

TEST_CASE("DamageNumbers hold, rise, bounce and end preserve step timers and motion") {
    const DamageNumbers rules{};

    DamageNumbers::HoldInput hold{};
    hold.mode = 2;
    auto held = rules.hold(hold);
    CHECK(held.count == 4);
    CHECK(held.mode == 3);
    CHECK(held.advance);
    hold.count = 1;
    held = rules.hold(hold);
    CHECK(held.count == 0);
    CHECK(held.mode == 2);
    CHECK_FALSE(held.advance);
    hold.count = 5;
    held = rules.hold(hold);
    CHECK(held.count == 4);
    CHECK_FALSE(held.advance);

    DamageNumbers::RiseInput rise{};
    rise.pos_y = 0x12340000;
    rise.pos_x_int = 0x0123;
    rise.count = 5;
    rise.mode = 2;
    auto risen = rules.rise(rise);
    CHECK(risen.pos_y == 0x12380000);
    CHECK(risen.count == 4);
    CHECK_FALSE(risen.advance);
    CHECK(risen.mode == 2);

    rise.pos_y = 0x00100000;
    rise.pos_x_int = -5;
    rise.count = 0;
    rise.mode = 255;
    risen = rules.rise(rise);
    CHECK(risen.pos_y == 0x00140000);
    CHECK(risen.count == 255);
    CHECK(risen.advance);
    CHECK(risen.mode == 0);
    CHECK(risen.vars0 == 0x8000);
    CHECK(risen.vars1 == -0x60000);
    CHECK(risen.anchor_y == 20);
    CHECK(risen.anchor_x == -5);

    // Signed high half plus 32-bit wrapping follows the original fixed-point adds.
    rise.pos_y = static_cast<bof3::i32>(0x7FFF0000u);
    rise.pos_x_int = 0x1234;
    rise.count = 0;
    rise.mode = 0;
    risen = rules.rise(rise);
    CHECK(risen.pos_y == static_cast<bof3::i32>(0x80030000u));
    CHECK(risen.anchor_y == -32765);

    DamageNumbers::BounceInput bounce{};
    bounce.pos_x = 0x000A0000;
    bounce.pos_y = 0x00050000;
    bounce.anchor_x = 0;
    bounce.anchor_y = 5;
    bounce.vx = 0x8000;
    bounce.vy = -0x60000;
    bounce.mode = 3;
    auto bounced = rules.bounce(bounce);
    CHECK(bounced.advance);
    CHECK(bounced.count == 10);
    CHECK(bounced.mode == 4);
    CHECK(bounced.pos_x == bounce.pos_x);
    CHECK(bounced.pos_y == bounce.pos_y);
    CHECK(bounced.vy == bounce.vy);

    bounce.pos_y = 0x00040000;
    bounced = rules.bounce(bounce);
    CHECK_FALSE(bounced.advance);
    CHECK(bounced.pos_x == 0x000A8000);
    CHECK(bounced.pos_y == static_cast<bof3::i32>(0xFFFE0000u));
    CHECK(bounced.vy == -0x4C000);

    bounce.pos_y = 0x00050000;
    bounce.anchor_y = 0;
    bounce.anchor_x = 10;
    bounced = rules.bounce(bounce);
    CHECK_FALSE(bounced.advance);
    CHECK(bounced.pos_x == 0x000A8000);

    bounce.pos_x = 0x7FFFFFFF;
    bounce.pos_y = 0x7FFFFFFF;
    bounce.anchor_x = 0;
    bounce.anchor_y = 0x7FFFFFFF;
    bounce.vx = 1;
    bounce.vy = 1;
    bounced = rules.bounce(bounce);
    CHECK_FALSE(bounced.advance);
    CHECK(bounced.pos_x == static_cast<bof3::i32>(0x80000000u));
    CHECK(bounced.pos_y == static_cast<bof3::i32>(0x80000000u));
    CHECK(bounced.vy == 0x14001);

    DamageNumbers::EndInput end{};
    auto ended = rules.end(end);
    CHECK(ended.count == 255);
    CHECK(ended.finish);
    end.count = 1;
    ended = rules.end(end);
    CHECK(ended.count == 0);
    CHECK_FALSE(ended.finish);
    end.count = 255;
    ended = rules.end(end);
    CHECK(ended.count == 254);
    CHECK_FALSE(ended.finish);
}

TEST_CASE("DamageNumbers draw selection and rolling animated digits preserve coordinates") {
    const DamageNumbers rules{};

    DamageNumbers::ViewInput view{};
    view.label = 0;
    view.mode = 2;
    view.x = 100;
    view.y = 50;
    view.palette = 3;
    view.value = 1234;
    auto plan = rules.view(view);
    CHECK(static_cast<bof3::i32>(plan.kind) == static_cast<bof3::i32>(DamageNumbers::DrawKind::RollingDigits));
    CHECK(plan.palette == 3);

    view.mode = 3;
    plan = rules.view(view);
    CHECK(static_cast<bof3::i32>(plan.kind) == static_cast<bof3::i32>(DamageNumbers::DrawKind::Number));
    CHECK(plan.x == 88);
    CHECK(plan.y == 50);
    CHECK(plan.palette == 3);
    CHECK(plan.value == 1234);

    view.x = -32768;
    plan = rules.view(view);
    CHECK(plan.x == 32756);

    const std::array<std::pair<bof3::u8, bof3::i32>, 5> labels{{
        {1, 2},
        {2, 1},
        {3, 0},
        {4, 0},
        {255, 0},
    }};
    for (const auto& [label, expected] : labels) {
        view.label = label;
        plan = rules.view(view);
        if (label <= 3) {
            CHECK(static_cast<bof3::i32>(plan.kind) == static_cast<bof3::i32>(DamageNumbers::DrawKind::Label));
            CHECK(plan.label == expected);
            CHECK(plan.x == -32768);
            CHECK(plan.palette == 3);
        } else {
            CHECK(static_cast<bof3::i32>(plan.kind) == static_cast<bof3::i32>(DamageNumbers::DrawKind::None));
        }
    }

    DamageNumbers::GlyphInput glyph{};
    glyph.digit = 9;
    glyph.index = 2;
    glyph.x = 200;
    glyph.y = -5;
    glyph.palette = 200;
    auto drawn = rules.rolling_glyph(glyph);
    CHECK(drawn.x == 172);
    CHECK(drawn.y == -5);
    CHECK(drawn.palette == 200);
    CHECK(drawn.value == 1);

    glyph.digit = -1;
    glyph.index = 0;
    glyph.x = 0;
    glyph.y = 40;
    drawn = rules.rolling_glyph(glyph);
    CHECK(drawn.x == -12);
    CHECK(drawn.value == 65535);

    glyph.digit = 3;
    glyph.index = 1;
    glyph.x = 0;
    drawn = rules.rolling_glyph(glyph);
    CHECK(drawn.x == -20);

    glyph.index = 0;
    glyph.x = 65535;
    drawn = rules.rolling_glyph(glyph);
    CHECK(drawn.x == -13);

    CHECK(rules.rolling_advance(0) == 1);
    CHECK(rules.rolling_advance(8) == 9);
    CHECK(rules.rolling_advance(9) == 0);
    CHECK(rules.rolling_advance(10) == 1);
    CHECK(rules.rolling_advance(19) == 0);
    CHECK(rules.rolling_advance(-1) == 0);
    CHECK(rules.rolling_advance(-2) == -1);
    CHECK(rules.rolling_advance(32767) == -8);
}

TEST_CASE("DamageNumbers policy is replaceable and validates callbacks") {
    DamageNumbers rules{};
    REQUIRE(rules.Valid());

    rules.start = [](const DamageNumbers::StartInput&) noexcept {
        return DamageNumbers::StartResult{11, -22, 3, 4, 5, 6};
    };
    const auto start = rules.start({});
    CHECK(start.x == 11);
    CHECK(start.y == -22);
    CHECK(start.timer == 3);
    CHECK(start.count == 4);
    CHECK(start.depth == 5);
    CHECK(start.mode == 6);

    rules.view = [](const DamageNumbers::ViewInput&) noexcept {
        DamageNumbers::DrawPlan plan{};
        plan.kind = DamageNumbers::DrawKind::Label;
        plan.label = 7;
        return plan;
    };
    const auto plan = rules.view({});
    CHECK(static_cast<bof3::i32>(plan.kind) == static_cast<bof3::i32>(DamageNumbers::DrawKind::Label));
    CHECK(plan.label == 7);

    rules.hold = [](const DamageNumbers::HoldInput&) noexcept { return DamageNumbers::HoldResult{9, 8, true}; };
    rules.rise = [](const DamageNumbers::RiseInput&) noexcept {
        return DamageNumbers::RiseResult{1, 2, 3, 4, 5, 6, 7, true};
    };
    rules.bounce = [](const DamageNumbers::BounceInput&) noexcept {
        return DamageNumbers::BounceResult{1, 2, 3, 4, 5, true};
    };
    rules.end = [](const DamageNumbers::EndInput&) noexcept { return DamageNumbers::EndResult{6, true}; };
    rules.rolling_advance = [](bof3::i16) noexcept { return bof3::i16{42}; };
    rules.rolling_glyph = [](const DamageNumbers::GlyphInput&) noexcept { return DamageNumbers::Glyph{1, 2, 3, 4}; };

    const auto held = rules.hold({});
    CHECK(held.count == 9);
    CHECK(held.mode == 8);
    CHECK(held.advance);
    const auto risen = rules.rise({});
    CHECK(risen.pos_y == 1);
    CHECK(risen.vars0 == 2);
    CHECK(risen.vars1 == 3);
    CHECK(risen.anchor_y == 4);
    CHECK(risen.anchor_x == 5);
    CHECK(risen.count == 6);
    CHECK(risen.mode == 7);
    CHECK(risen.advance);
    const auto bounced = rules.bounce({});
    CHECK(bounced.pos_x == 1);
    CHECK(bounced.pos_y == 2);
    CHECK(bounced.vy == 3);
    CHECK(bounced.count == 4);
    CHECK(bounced.mode == 5);
    CHECK(bounced.advance);
    const auto ended = rules.end({});
    CHECK(ended.count == 6);
    CHECK(ended.finish);
    CHECK(rules.rolling_advance(0) == 42);
    const auto glyph = rules.rolling_glyph({});
    CHECK(glyph.x == 1);
    CHECK(glyph.y == 2);
    CHECK(glyph.palette == 3);
    CHECK(glyph.value == 4);
    CHECK(rules.Valid());

    rules.start = nullptr;
    CHECK_FALSE(rules.Valid());
    rules = DamageNumbers{};
    rules.rolling_glyph = nullptr;
    CHECK_FALSE(rules.Valid());
}

} // namespace
