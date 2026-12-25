#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/route_wait.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {
using Rules = bof3::RouteWait;
using Facing = Rules::Facing;

TEST_CASE("Route waits expire on the dispatch after the last countdown") {
    const Rules rules;
    for (bof3::u32 ticks : {0u, 1u, 255u, 65536u}) {
        const auto result = rules.advance(ticks);
        CHECK(result.remaining == (ticks ? ticks - 1 : 0));
        CHECK(result.resume == (ticks == 0));
    }
    CHECK(rules.respond({false, true, true, false}) == Rules::Step::Blocked);
    CHECK(rules.respond({true, false, false, false}) == Rules::Step::Blocked);
    CHECK(rules.respond({true, true, false, false}) == Rules::Step::Move);
    CHECK(rules.respond({true, true, true, false}) == Rules::Step::Resume);
    CHECK(rules.respond({true, true, true, true}) == Rules::Step::Restore);
}

TEST_CASE("Free facing follows live actor probes and per-world preferences") {
    Rules rules;
    const Rules other;
    constexpr std::array<bof3::u8, 4> kOrder{5, 1, 7, 3};
    CHECK(rules.alternative(Facing::North, kOrder, 0) == Facing::South);
    CHECK(rules.alternative(Facing::North, kOrder, kOrder.size()) == Facing::None);
    CHECK(rules.rotate(Facing::West) == Facing::North);
    CHECK(rules.rotate(Facing::None) == Facing::None);
    rules.alternative = [](Facing leader, std::span<const bof3::u8>, bof3::usize) noexcept { return leader; };
    CHECK(rules.alternative(Facing::North, kOrder, 0) == Facing::North);
    CHECK(other.alternative(Facing::North, kOrder, 0) == Facing::South);
    rules.synchronize = nullptr;
    CHECK_FALSE(rules.Valid());
    CHECK(other.Valid());
}

TEST_CASE("A slope takes precedence over a route lock and leaves the scratch flag alone") {
    const Rules rules;
    for (bof3::u32 bits = 0; bits < 64; ++bits) {
        const Rules::Activity input{bool(bits & 1), bool(bits & 2),  bool(bits & 4),
                                    bool(bits & 8), bool(bits & 16), bool(bits & 32)};
        const auto result = rules.synchronize(input);
        if (input.slope) {
            CHECK(result.action == (input.walking && input.moving ? Rules::Motion::Slope : Rules::Motion::Keep));
        } else if (input.locked) {
            CHECK(result.action == Rules::Motion::Stop);
        } else {
            CHECK(result.action == Rules::Motion::Update);
            CHECK(result.moving == (input.unset || !input.matches));
        }
        CHECK(result.reset == (!input.slope && !input.locked && input.unset));
    }
}
} // namespace
