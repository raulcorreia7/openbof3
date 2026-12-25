#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/block_motion.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3;

constexpr bof3::i32 Fix(bof3::i32 integer, bof3::u32 fraction = 0u) {
    return static_cast<bof3::i32>((static_cast<bof3::u32>(static_cast<bof3::u16>(integer)) << 16) | fraction);
}

bool ReferenceSolid(bof3::u32 code) {
    const bof3::u32 low = code & 0xffu;
    return low != 0u && low != 0xc0u && (code & 0xf0u) != 0x80u && (code & 0xf0u) != 0xa0u && low != 0x20u;
}

TEST_CASE("BlockMotion cell classification matches the pinned solidity rule") {
    BlockMotion blocks{};
    REQUIRE(blocks.Valid());
    for (bof3::u32 code = 0; code < 0x10000u; ++code) {
        CHECK(blocks.solid(code) == ReferenceSolid(code));
    }
    for (bof3::u32 code : {0u, 0x20u, 0x80u, 0xa0u, 0xc0u, 0x120u, 0x1c0u, 0xffu, 0x7fffu}) {
        CHECK(blocks.solid(code) == ReferenceSolid(code));
    }
}

TEST_CASE("BlockMotion path probe preserves corner order, height samples and actor signalling") {
    BlockMotion blocks{};
    struct Log {
        bof3::u32 count{};
        bof3::i32 find_x{}, find_y{}, find_reach{};
        bof3::u32 signalled{0xffu}, signal_calls{};
        bof3::i32 solid_calls{};
        bof3::i32 height_calls{};
        bof3::u32 solid_mask{};
        std::array<bof3::i32, 4> heights{10, 10, 10, 10};
    } log;
    // Static callbacks use a function-local pointer only during each call.
    static Log* active = nullptr;
    active = &log;
    const auto probe = [&](bof3::i32 x, bof3::i32 y) {
        BlockMotion::PathProbe p{};
        p.x = x;
        p.y = y;
        p.find = [](bof3::i32 x, bof3::i32 y, bof3::i32 reach) -> bof3::i32 {
            active->find_x = x;
            active->find_y = y;
            active->find_reach = reach;
            return 3;
        };
        p.signal = [](bof3::u32 slot) {
            active->signalled = slot;
            ++active->signal_calls;
        };
        p.solid = [](bof3::i32 cx, bof3::i32 cy) -> bof3::i32 {
            (void)cx;
            (void)cy;
            ++active->solid_calls;
            const auto bit = static_cast<bof3::u32>(active->solid_calls - 1);
            return (active->solid_mask >> bit) & 1u;
        };
        p.height = [](bof3::i32 x, bof3::i32 y) -> bof3::i32 {
            (void)x;
            (void)y;
            ++active->height_calls;
            return active->heights[static_cast<bof3::u32>(active->height_calls - 1)];
        };
        return blocks.blocked(p);
    };

    // Open flat quad: find sees the unmasked point with reach 1, signal is forwarded,
    // all four solid tests and height samples run in order.
    CHECK_FALSE(probe(Fix(4, 0x1234u), Fix(7, 0xabcd)));
    CHECK(log.find_x == Fix(4, 0x1234u));
    CHECK(log.find_y == Fix(7, 0xabcd));
    CHECK(log.find_reach == 1);
    CHECK(log.signalled == 3u);
    CHECK(log.signal_calls == 1u);
    CHECK(log.solid_calls == 4);
    CHECK(log.height_calls == 4);

    // First, second, third and fourth solid corners short-circuit in that order.
    for (bof3::u32 corner = 0; corner < 4; ++corner) {
        log = {};
        active = &log;
        log.solid_mask = 1u << corner;
        CHECK(probe(Fix(-2, 0x10u), Fix(9, 0x20u)));
        CHECK(log.height_calls == static_cast<bof3::i32>(corner));
        CHECK(log.solid_calls == static_cast<bof3::i32>(corner + 1));
    }

    // Uneven heights only fail after every solid and height probe has run.
    log = {};
    active = &log;
    log.heights = {12, 12, 12, 11};
    CHECK(probe(Fix(0), Fix(0)));
    CHECK(log.height_calls == 4);
    log = {};
    active = &log;
    log.heights = {12, 11, 12, 12};
    CHECK(probe(Fix(0), Fix(0)));
    log = {};
    active = &log;
    log.heights = {12, 12, 11, 12};
    CHECK(probe(Fix(0), Fix(0)));

    // GAME_NONE masks the signed -1 sentinel and suppresses the signal.
    log = {};
    BlockMotion::PathProbe none{};
    none.x = 0;
    none.y = 0;
    none.find = [](bof3::i32, bof3::i32, bof3::i32) -> bof3::i32 { return -1; };
    none.signal = [](bof3::u32) { active->signal_calls++; };
    none.solid = [](bof3::i32, bof3::i32) -> bof3::i32 { return 0; };
    none.height = [](bof3::i32, bof3::i32) -> bof3::i32 { return 0; };
    active = &log;
    CHECK_FALSE(blocks.blocked(none));
    CHECK(log.signal_calls == 0u);

    // Coordinates are masked to whole cells before the solid probe, with 16-bit cell wrap.
    log = {};
    static bof3::i32 first_x = 0;
    static bof3::i32 first_y = 0;
    first_x = first_y = 0;
    BlockMotion::PathProbe masked{};
    masked.x = Fix(5, 0xffffu);
    masked.y = Fix(6, 0x1234u);
    masked.find = [](bof3::i32, bof3::i32, bof3::i32) -> bof3::i32 { return 0xff; };
    masked.signal = [](bof3::u32) {};
    masked.solid = [](bof3::i32 cx, bof3::i32 cy) -> bof3::i32 {
        if (first_x == 0 && first_y == 0) {
            first_x = cx;
            first_y = cy;
        }
        return 0;
    };
    masked.height = [](bof3::i32, bof3::i32) -> bof3::i32 { return 1; };
    active = &log;
    CHECK_FALSE(blocks.blocked(masked));
    CHECK(first_x == 5);
    CHECK(first_y == 6);

    // Per-world override and validity.
    BlockMotion custom{};
    custom.solid = [](bof3::u32) noexcept { return true; };
    CHECK(custom.solid(0u));
    CHECK(blocks.solid(0u) == ReferenceSolid(0u));
    custom.blocked = [](BlockMotion::PathProbe) noexcept { return false; };
    custom.claim = [](bof3::i32, bof3::i32, BlockMotion::CellEffects) noexcept { return 73u; };
    custom.release = nullptr;
    CHECK_FALSE(custom.blocked(masked));
    CHECK(custom.claim(0, 0, {}) == 73u);
    CHECK_FALSE(custom.Valid());
    custom.release = blocks.release;
    CHECK(custom.Valid());
    custom.solid = nullptr;
    CHECK_FALSE(custom.Valid());
    CHECK(blocks.Valid());
    active = nullptr;
}

TEST_CASE("BlockMotion claim and release mirror fractional cell footprint and save order") {
    BlockMotion blocks{};
    struct Trace {
        bof3::u32 cells[32]{};
        bof3::u32 heights[32]{};
        bof3::i32 cx[32]{}, cy[32]{};
        bof3::u32 count{}, height_count{};
        bof3::u32 writes{};
    } trace;
    static Trace* state = nullptr;
    state = &trace;

    BlockMotion::CellEffects fx{
        [](bof3::i32 x, bof3::i32 y, bof3::u32 value) {
            state->heights[state->height_count] = value;
            state->cx[state->height_count] = x;
            state->cy[state->height_count] = y;
            ++state->height_count;
        },
        [](bof3::i32 x, bof3::i32 y) -> bof3::u32 {
            (void)x;
            (void)y;
            return 0x40u + state->writes;
        },
        [](bof3::i32 x, bof3::i32 y, bof3::u32 code) {
            state->cells[state->count] = code;
            state->cx[state->count] = x;
            state->cy[state->count] = y;
            (void)y;
            ++state->count;
            ++state->writes;
        },
    };

    // Integer-aligned coordinates claim one cell and restore only that cell.
    bof3::u32 saved = blocks.claim(Fix(5), Fix(-9), fx);
    CHECK(saved == 0x40u);
    CHECK(trace.height_count == 1u);
    CHECK(trace.count == 1u);
    CHECK(trace.heights[0] == 0x10u);
    CHECK(trace.cells[0] == 0x11u);
    CHECK(trace.cx[0] == 5);
    CHECK(trace.cy[0] == -9);
    state = &trace;
    trace = {};
    trace.writes = 1u;
    blocks.release(Fix(5), Fix(-9), saved, fx);
    CHECK(trace.height_count == 1u);
    CHECK(trace.heights[0] == 0u);
    CHECK(trace.cells[0] == 0x40u);

    // Both fractional halves claim four cells in x, y, then diagonal order.
    trace = {};
    saved = blocks.claim(Fix(5, 0x100u), Fix(9, 0x200u), fx);
    CHECK(saved == (0x40u | (0x41u << 8) | (0x42u << 16) | (0x43u << 24)));
    CHECK(trace.height_count == 4u);
    CHECK(trace.count == 4u);
    CHECK(trace.cells[0] == 0x11u);
    CHECK(trace.cells[1] == 0x11u);
    CHECK(trace.cells[2] == 0x11u);
    CHECK(trace.cells[3] == 0x11u);
    CHECK(trace.cx[0] == 5);
    CHECK(trace.cy[0] == 9);
    CHECK(trace.cx[1] == 6);
    CHECK(trace.cy[1] == 9);
    CHECK(trace.cx[2] == 5);
    CHECK(trace.cy[2] == 10);
    CHECK(trace.cx[3] == 6);
    CHECK(trace.cy[3] == 10);
    trace = {};
    blocks.release(Fix(5, 0x100u), Fix(9, 0x200u), saved, fx);
    CHECK(trace.count == 4u);
    CHECK(trace.heights[0] == 0u);
    CHECK(trace.heights[3] == 0u);
    CHECK(trace.cells[0] == 0x40u);
    CHECK(trace.cells[1] == 0x41u);
    CHECK(trace.cells[2] == 0x42u);
    CHECK(trace.cells[3] == 0x43u);

    // Fractional x only claims the leading and next column cells.
    trace = {};
    saved = blocks.claim(Fix(2, 1u), Fix(3), fx);
    CHECK(trace.count == 2u);
    CHECK(trace.cx[0] == 2);
    CHECK(trace.cy[0] == 3);
    CHECK(trace.cx[1] == 3);
    CHECK(trace.cy[1] == 3);
    CHECK(saved == (0x40u | (0x41u << 8)));

    // 16-bit cell coordinate wrap on the +1 neighbor.
    trace = {};
    (void)blocks.claim(Fix(0x7fff, 1u), Fix(0), fx);
    CHECK(trace.cx[1] == -32768);
    state = nullptr;
}

TEST_CASE("BlockMotion push, slide, shatter and start responses preserve retail state rules") {
    BlockMotion blocks{};

    const auto push = blocks.push(5u, -1, 0, Fix(10, 0x4000u), Fix(20, 0x8000u));
    CHECK(push.direction == 5u);
    CHECK(push.vx == -2);
    CHECK(push.vy == 0);
    CHECK(push.timer == 16u);
    CHECK(push.move_x == Fix(10, 0x4000u) - 32);
    CHECK(push.move_y == Fix(20, 0x8000u));
    CHECK(blocks.push_response(false) == BlockMotion::Response::Slide);
    CHECK(blocks.push_response(true) == BlockMotion::Response::Shatter);

    // Timer counts down before movement is applied; zero wraps instead of finishing.
    const auto moving = blocks.slide(Fix(10), Fix(20), 2, -3, 3u, true);
    CHECK(moving.x == Fix(10) + 2);
    CHECK(moving.y == Fix(20) - 3);
    CHECK(moving.timer == 2u);
    CHECK_FALSE(moving.finished);
    CHECK(moving.flag == BlockMotion::FlagAction::None);
    const auto wrapped = blocks.slide(Fix(10), Fix(20), 2, -3, 0u, true);
    CHECK(wrapped.timer == 255u);
    CHECK_FALSE(wrapped.finished);
    CHECK(wrapped.x == Fix(10) + 2);

    // Finishing in Angel Tower Lower sets flag only at the exact half-cell target.
    const auto angel = blocks.slide(BlockMotion::kAngelX - 1, BlockMotion::kAngelY, 1, 0, 1u, true);
    CHECK(angel.finished);
    CHECK(angel.x == BlockMotion::kAngelX);
    CHECK(angel.y == BlockMotion::kAngelY);
    CHECK(angel.flag == BlockMotion::FlagAction::Set);
    const auto elsewhere = blocks.slide(Fix(0), Fix(0), 0, 0, 1u, true);
    CHECK(elsewhere.finished);
    CHECK(elsewhere.flag == BlockMotion::FlagAction::Clear);
    const auto outside = blocks.slide(BlockMotion::kAngelX, BlockMotion::kAngelY, 0, 0, 1u, false);
    CHECK(outside.finished);
    CHECK(outside.flag == BlockMotion::FlagAction::None);

    // Shatter countdown wraps from zero and clears only when reaching zero.
    const auto zero = blocks.shatter(0u);
    CHECK(zero.timer == 255u);
    CHECK_FALSE(zero.clear);
    const auto two = blocks.shatter(2u);
    CHECK(two.timer == 1u);
    CHECK_FALSE(two.clear);
    const auto one = blocks.shatter(1u);
    CHECK(one.timer == 0u);
    CHECK(one.clear);

    // Start initializes the actor and advances mode with 8-bit wrap.
    const auto start = blocks.start(0xffu, 7u);
    CHECK(start.direction == 1u);
    CHECK(start.tint_r == -0x80);
    CHECK(start.tint_g == -0x80);
    CHECK(start.tint_b == -0x80);
    CHECK(start.voice_flags == 1u);
    CHECK(start.scratch_row == 7u);
    CHECK(start.param == 0u);
    CHECK(start.mode == 0u);

    // Replacement policies are per world and null callbacks invalidate.
    BlockMotion custom{};
    custom.shatter = [](bof3::u32 timer) noexcept { return BlockMotion::Shatter{timer, true}; };
    CHECK(custom.shatter(9u).clear);
    CHECK_FALSE(blocks.shatter(9u).clear);
    custom.shatter = nullptr;
    CHECK_FALSE(custom.Valid());
    CHECK(blocks.Valid());
}

} // namespace
