#include <bof3/rock_collision.hpp>
#include <bof3/types.hpp>

#include <doctest/doctest.h>
#include <string>

namespace {

using namespace bof3;

// The disc lookup returns a signed byte even when the caller supplied a wider ID.
constexpr bof3::i32 provider_slot(bof3::u32 id) noexcept {
    const auto byte = static_cast<bof3::u8>(id);
    return byte < 128 ? byte : byte - 256;
}

template <class Context> bof3::i32 hook_grid(void* context, bof3::i32 cell_x, bof3::i32 cell_y) {
    return static_cast<Context*>(context)->grid(cell_x, cell_y);
}

template <class Context> bof3::i32 hook_height(void* context, bof3::i32 x, bof3::i32 y) {
    return static_cast<Context*>(context)->height(x, y);
}

template <class Context> bof3::i32 hook_code(void* context, bof3::i32 cell_x, bof3::i32 cell_y) {
    return static_cast<Context*>(context)->code(cell_x, cell_y);
}

template <class Context> bof3::i32 hook_probe(void* context, bof3::i32 x, bof3::i32 y, bof3::u32 direction) {
    return static_cast<Context*>(context)->probe(x, y, direction);
}

template <class Context> bof3::i32 hook_find_actor(void* context, bof3::i32 x, bof3::i32 y, bof3::i32 reach) {
    return static_cast<Context*>(context)->find_actor(x, y, reach);
}

template <class Context> void hook_signal_actor(void* context, bof3::i32 slot) {
    static_cast<Context*>(context)->signal_actor(slot);
}

template <class Context> bof3::i32 hook_find_party(void* context, bof3::i32 x, bof3::i32 y, bof3::i32 reach) {
    return static_cast<Context*>(context)->find_party(x, y, reach);
}

template <class Context> void hook_signal_party(void* context, bof3::i32 slot) {
    static_cast<Context*>(context)->signal_party(slot);
}

template <class Context> void hook_set_mode_end(void* context) {
    static_cast<Context*>(context)->set_mode_end();
}

template <class Context> void hook_anim_step_loop(void* context) {
    static_cast<Context*>(context)->anim_step_loop();
}

template <class Context> void hook_set_draw_mode(void* context) {
    static_cast<Context*>(context)->set_draw_mode();
}

TEST_CASE("RockCollision defaults are valid and nested rules remain replaceable") {
    RockCollision rules{};
    REQUIRE(rules.valid());
    CHECK(rules.rock_hit != nullptr);
    CHECK(rules.projectile_hit != nullptr);

    // A replaced cell rule is used by the default point walk without probing callbacks.
    rules.cell_blocked = [](void*, const RockCollision::CellQuery&) noexcept { return true; };
    RockCollision::PointQuery point{};
    point.x = 0x00058000;
    point.y = 0x00068000;
    point.velocity_x = 1;
    CHECK(rules.point_blocked(rules.context, point, rules));

    // Replaced point rules receive the coordinates transformed by ahead/edge.
    struct Move {
        bof3::i32 x{}, y{};
        bof3::i32 calls{};
        bool result{true};
    };
    Move move;
    RockCollision custom{};
    custom.context = &move;
    custom.point_blocked = [](void* context, const RockCollision::PointQuery& query, const RockCollision&) noexcept {
        auto* move = static_cast<Move*>(context);
        move->x = query.x;
        move->y = query.y;
        ++move->calls;
        return move->result;
    };
    RockCollision::AheadQuery ahead{};
    ahead.point.x = 0x00010000;
    ahead.point.y = 0x00020000;
    ahead.step_x = 1;
    ahead.step_y = -2;
    CHECK(custom.blocked_ahead(custom.context, ahead, custom));
    CHECK(move.calls == 1);
    CHECK(move.x == 0x00010002);
    CHECK(move.y == 0x0001FFFC);

    RockCollision::PointQuery edge{};
    edge.x = 0x00028000;
    edge.y = 0x00010000;
    edge.direction = RockCollision::kFacingRight;
    move.result = false;
    CHECK_FALSE(custom.blocked_at_edge(custom.context, edge, custom));
    CHECK(move.calls == 2);
    CHECK(move.x == 0x00038000);
    CHECK(move.y == 0x00010000);

    // Empty default queries fail without dereferencing missing hooks.
    RockCollision empty{};
    CHECK_FALSE(empty.cell_blocked(empty.context, RockCollision::CellQuery{}));
    CHECK_FALSE(empty.point_blocked(empty.context, RockCollision::PointQuery{}, empty));
    CHECK_FALSE(empty.blocked_ahead(empty.context, RockCollision::AheadQuery{}, empty));
    CHECK_FALSE(empty.blocked_at_edge(empty.context, RockCollision::PointQuery{}, empty));
    CHECK_FALSE(empty.rock_hit(empty.context, RockCollision::HitQuery{}));
    CHECK_FALSE(empty.projectile_hit(empty.context, RockCollision::ProjectileQuery{}));

    // Every replaceable rule is required for a valid policy.
    RockCollision invalid{};
    invalid.cell_blocked = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = RockCollision{};
    invalid.point_blocked = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = RockCollision{};
    invalid.blocked_ahead = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = RockCollision{};
    invalid.blocked_at_edge = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = RockCollision{};
    invalid.rock_hit = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = RockCollision{};
    invalid.projectile_hit = nullptr;
    CHECK_FALSE(invalid.valid());
}

TEST_CASE("RockCollision cell test narrows coordinates and keeps grid, height, code order") {
    RockCollision rules{};
    struct Trace {
        bof3::i32 grid_result{1}, height_result{0}, code_result{0};
        bof3::i32 grid_x{}, grid_y{}, height_x{}, height_y{}, code_x{}, code_y{};
        std::string events;

        void clear_observations() {
            grid_x = 0;
            grid_y = 0;
            height_x = 0;
            height_y = 0;
            code_x = 0;
            code_y = 0;
            events.clear();
        }

        bof3::i32 grid(bof3::i32 x, bof3::i32 y) {
            grid_x = x;
            grid_y = y;
            events.push_back('g');
            return grid_result;
        }

        bof3::i32 height(bof3::i32 x, bof3::i32 y) {
            height_x = x;
            height_y = y;
            events.push_back('h');
            return height_result;
        }

        bof3::i32 code(bof3::i32 x, bof3::i32 y) {
            code_x = x;
            code_y = y;
            events.push_back('c');
            return code_result;
        }
    };
    Trace trace;
    const auto check = [&](bof3::i32 raw_x, bof3::i32 raw_y, bof3::i16 z, bool expected) {
        trace.clear_observations();
        RockCollision::CellQuery query{
            raw_x, raw_y, z, &trace, &hook_grid<Trace>, &hook_height<Trace>, &hook_code<Trace>};
        CHECK(rules.cell_blocked(rules.context, query) == expected);
    };

    // Empty grid cell short-circuits before any height or cell-code callback.
    trace = {};
    trace.grid_result = 0;
    check(0x10001, 0x1FFFF, 10, true);
    CHECK(trace.events == "g");
    CHECK(trace.grid_x == 1);
    CHECK(trace.grid_y == -1);

    // Present cell samples height then code with the narrowed, whole-cell origin.
    trace = {};
    trace.height_result = 10;
    trace.code_result = 0x10;
    check(0x10001, 0x1FFFF, 10, true);
    CHECK(trace.events == "ghc");
    CHECK(trace.height_x == 0x00010000);
    CHECK(trace.height_y == static_cast<bof3::i32>(0xFFFF0000u));
    CHECK(trace.code_x == 1);
    CHECK(trace.code_y == -1);

    // Equal height accepts the special solid cell classes only.
    trace = {};
    trace.height_result = 10;
    for (const bof3::i32 cell_code : {0x10, 0x20, 0x30, 0xA0, 0x120, 0xF0, 0x0F}) {
        trace.code_result = cell_code;
        const bool special = (cell_code & 0xF0) == 0xF0 || (cell_code & 0xFF) == 0x10 || (cell_code & 0xF0) == 0x20 ||
                             (cell_code & 0xF0) == 0xA0;
        check(0x20000, 0x30000, 10, special);
    }

    // Cliff code accepts a drop of at most 256; 257 does not.
    trace = {};
    trace.height_result = 0;
    trace.code_result = 0xF0;
    check(0x10000, 0x10000, 256, true);
    check(0x10000, 0x10000, 257, false);
    trace.code_result = 0;
    check(0x10000, 0x10000, 257, false);

    // Rock below sampled ground is blocked; above it with an ordinary cell is not.
    trace = {};
    trace.height_result = 5;
    trace.code_result = 0;
    check(0x10000, 0x10000, 4, true);
    check(0x10000, 0x10000, 6, false);
    check(0x10000, 0x10000, 32767, false);
    check(0x10000, 0x10000, -32768, true);

    // Signed 16-bit truncation of negative origins.
    trace = {};
    trace.grid_result = 1;
    trace.height_result = 0;
    trace.code_result = 0;
    check(-2, -3, 0, false);
    CHECK(trace.code_x == -2);
    CHECK(trace.code_y == -3);
    CHECK(trace.height_x == static_cast<bof3::i32>(0xFFFE0000u));
    CHECK(trace.height_y == static_cast<bof3::i32>(0xFFFD0000u));
}

TEST_CASE("RockCollision point walk preserves velocity branch, probe order and cell wrap") {
    RockCollision rules{};
    struct Trace {
        bof3::i32 grid_results[8]{1, 1, 1, 1, 1, 1, 1, 1};
        bof3::i32 height_results[8]{};
        bof3::i32 code_results[8]{};
        bof3::i32 probe_results[8]{1, 1, 1, 1, 1, 1, 1, 1};
        bof3::i32 grid_count{}, height_count{}, code_count{}, probe_count{};
        bof3::i32 grid_x[8]{}, grid_y[8]{};
        bof3::i32 height_x[8]{}, height_y[8]{};
        bof3::i32 code_x[8]{}, code_y[8]{};
        bof3::i32 probe_x[8]{}, probe_y[8]{};
        bof3::u32 probe_dir[8]{};
        std::string events;

        bof3::i32 grid(bof3::i32 x, bof3::i32 y) {
            const bof3::i32 i = grid_count++;
            grid_x[i] = x;
            grid_y[i] = y;
            events.push_back('g');
            return grid_results[i & 7];
        }

        bof3::i32 height(bof3::i32 x, bof3::i32 y) {
            const bof3::i32 i = height_count++;
            height_x[i] = x;
            height_y[i] = y;
            events.push_back('h');
            return height_results[i & 7];
        }

        bof3::i32 code(bof3::i32 x, bof3::i32 y) {
            const bof3::i32 i = code_count++;
            code_x[i] = x;
            code_y[i] = y;
            events.push_back('c');
            return code_results[i & 7];
        }

        bof3::i32 probe(bof3::i32 x, bof3::i32 y, bof3::u32 direction) {
            const bof3::i32 i = probe_count++;
            probe_x[i] = x;
            probe_y[i] = y;
            probe_dir[i] = direction;
            events.push_back('p');
            return probe_results[i & 7];
        }
    };
    Trace trace;
    const auto make_query = [&]() {
        RockCollision::PointQuery q{};
        q.actor_z = 10;
        q.direction = 3;
        q.context = &trace;
        q.height_probe = &hook_probe<Trace>;
        q.grid = &hook_grid<Trace>;
        q.height_sample = &hook_height<Trace>;
        q.cell_code = &hook_code<Trace>;
        return q;
    };

    // First cell grid-empty stops before the height/code probes.
    trace = {};
    trace.grid_results[0] = 0;
    auto p = make_query();
    p.x = 0x00058000;
    p.y = 0x00068000;
    p.velocity_x = 1;
    CHECK(rules.point_blocked(rules.context, p, rules));
    CHECK(trace.events == "g");
    CHECK(trace.grid_x[0] == 5);
    CHECK(trace.grid_y[0] == 6);

    // Open first cell with zero x fraction fails without a height probe.
    trace = {};
    p = make_query();
    p.x = 0x00020000;
    p.y = 0x00030001;
    p.velocity_x = 5;
    CHECK_FALSE(rules.point_blocked(rules.context, p, rules));
    CHECK(trace.events == "ghc");
    CHECK(trace.probe_count == 0);

    // Probe without uneven ground and a nonpositive x velocity stops after one probe.
    trace = {};
    trace.probe_results[0] = 0;
    p = make_query();
    p.x = 0x00028000;
    p.y = 0x00030001;
    p.velocity_x = -1;
    CHECK_FALSE(rules.point_blocked(rules.context, p, rules));
    CHECK(trace.events == "ghcp");
    CHECK(trace.probe_x[0] == 0x00028000);
    CHECK(trace.probe_y[0] == 0x00030001);
    CHECK(trace.probe_dir[0] == 3u);
    CHECK(trace.height_count == 1);

    // Uneven ground above the rock blocks immediately, before the next cell.
    trace = {};
    trace.height_results[0] = 10;
    trace.height_results[1] = 11;
    p = make_query();
    p.x = 0x00028000;
    p.y = 0x00030001;
    p.velocity_x = 5;
    CHECK(rules.point_blocked(rules.context, p, rules));
    CHECK(trace.events == "ghcph");
    CHECK(trace.height_x[1] == 0x00028000);
    CHECK(trace.height_y[1] == 0x00030001);
    CHECK(trace.grid_count == 1);

    // Uneven ground at or below the rock continues to the next cell; 16-bit x wraps.
    trace = {};
    trace.grid_results[1] = 0;
    trace.height_results[0] = 10;
    trace.height_results[1] = 10;
    p = make_query();
    p.x = 0x7FFF8001;
    p.y = 0x00030001;
    p.velocity_x = 5;
    CHECK(rules.point_blocked(rules.context, p, rules));
    CHECK(trace.events == "ghcphg");
    CHECK(trace.grid_count == 2);
    CHECK(trace.grid_x[1] == -32768);
    CHECK(trace.grid_y[1] == 3);

    // Zero x velocity uses the y branch; probe args swap axes, y next cell wraps.
    trace = {};
    trace.grid_results[1] = 1;
    trace.height_results[0] = 10;
    trace.height_results[1] = 10;
    trace.height_results[2] = 10;
    trace.code_results[1] = 0x20;
    p = make_query();
    p.x = 0x00030001;
    p.y = 0x7FFF8001;
    p.velocity_x = 0;
    p.velocity_y = 1;
    CHECK(rules.point_blocked(rules.context, p, rules));
    CHECK(trace.events == "ghcphghc");
    CHECK(trace.probe_x[0] == 0x00030001);
    CHECK(trace.probe_y[0] == static_cast<bof3::i32>(0x7FFF8000u));
    CHECK(trace.grid_x[1] == 3);
    CHECK(trace.grid_y[1] == -32768);

    // Zero y fraction and nonpositive y velocity exit without a second cell.
    trace = {};
    p = make_query();
    p.x = 0x00030001;
    p.y = 0x00040000;
    p.velocity_x = 0;
    p.velocity_y = 1;
    CHECK_FALSE(rules.point_blocked(rules.context, p, rules));
    CHECK(trace.events == "ghc");
    trace = {};
    trace.probe_results[0] = 1;
    trace.height_results[0] = 10;
    trace.height_results[1] = 10;
    p = make_query();
    p.x = 0x00030001;
    p.y = 0x00048001;
    p.velocity_x = 0;
    p.velocity_y = -1;
    CHECK_FALSE(rules.point_blocked(rules.context, p, rules));
    CHECK(trace.events == "ghcph");
    CHECK(trace.grid_count == 1);

    // Full 32-bit negative coordinates keep arithmetic 16.16 halves and half-cell probe.
    trace = {};
    trace.grid_results[0] = 1;
    trace.height_results[0] = 0;
    trace.probe_results[0] = 0;
    p = make_query();
    p.x = static_cast<bof3::i32>(0xFFFFFFFFu);
    p.y = static_cast<bof3::i32>(0xFFFFFFFFu);
    p.velocity_x = -1;
    CHECK_FALSE(rules.point_blocked(rules.context, p, rules));
    CHECK(trace.events == "ghcp");
    CHECK(trace.grid_x[0] == -1);
    CHECK(trace.grid_y[0] == -1);
    CHECK(trace.probe_x[0] == static_cast<bof3::i32>(0xFFFF8000u));
    CHECK(trace.probe_y[0] == -1);
}

TEST_CASE("RockCollision ahead and edge transforms match retail facing arithmetic") {
    struct Move {
        bof3::i32 x{}, y{};
        bof3::i32 calls{};
        bool result{true};
    };
    Move move;
    RockCollision rules{};
    rules.context = &move;
    rules.point_blocked = [](void* context, const RockCollision::PointQuery& query, const RockCollision&) noexcept {
        auto* move = static_cast<Move*>(context);
        move->x = query.x;
        move->y = query.y;
        ++move->calls;
        return move->result;
    };

    // Ahead adds twice the supplied facing step, including 32-bit wrap.
    RockCollision::AheadQuery ahead{};
    ahead.point.x = 0x00010000;
    ahead.point.y = 0x00020000;
    ahead.step_x = 1;
    ahead.step_y = -2;
    CHECK(rules.blocked_ahead(rules.context, ahead, rules));
    CHECK(move.x == 0x00010002);
    CHECK(move.y == 0x0001FFFC);
    CHECK(move.calls == 1);

    ahead.point.x = static_cast<bof3::i32>(0x7FFFFFFFu);
    ahead.point.y = 0x00000001;
    ahead.step_x = 1;
    ahead.step_y = 1;
    CHECK(rules.blocked_ahead(rules.context, ahead, rules));
    CHECK(move.x == static_cast<bof3::i32>(0x80000001u));
    CHECK(move.y == 0x00000003);
    CHECK(move.calls == 2);

    // Edge moves only on the half-cell bit of the active cardinal facing.
    struct EdgeCase {
        bof3::u8 direction;
        bof3::i32 x, y;
        bof3::i32 expected_x, expected_y;
    };
    const EdgeCase cases[] = {
        {1, 0x00028000, 0x00030000, 0x00028000, 0x00020000}, // up, bit 15 clear: y - 1
        {1, 0x00028000, 0x00038000, 0x00028000, 0x00038000}, // up, bit 15 set: unchanged
        {3, 0x00028000, 0x00030000, 0x00038000, 0x00030000}, // right, bit 15 set: x + 1
        {3, 0x00027FFF, 0x00030000, 0x00027FFF, 0x00030000}, // right, bit 15 clear: unchanged
        {5, 0x00028000, 0x00038000, 0x00028000, 0x00048000}, // down, bit 15 set: y + 1
        {5, 0x00028000, 0x00037FFF, 0x00028000, 0x00037FFF}, // down, bit 15 clear: unchanged
        {7, 0x00027FFF, 0x00030000, 0x00017FFF, 0x00030000}, // left, bit 15 clear: x - 1
        {7, 0x00028000, 0x00030000, 0x00028000, 0x00030000}, // left, bit 15 set: unchanged
        {0, 0x00028000, 0x00038000, 0x00028000, 0x00038000}, // diagonal: unchanged
        {2, 0x00027FFF, 0x00037FFF, 0x00027FFF, 0x00037FFF},
        {4, 0x00028000, 0x00038000, 0x00028000, 0x00038000},
        {6, 0x00027FFF, 0x00037FFF, 0x00027FFF, 0x00037FFF},
        {1, 0x00000000, 0x00000000, 0x00000000, static_cast<bof3::i32>(0xFFFF0000u)},
        {5, 0x00000000, static_cast<bof3::i32>(0xFFFF8000u), 0x00000000, 0x00008000},
        {3, 0x00008000, 0x00000000, 0x00018000, 0x00000000},
        {7, 0x00000000, 0x00000000, static_cast<bof3::i32>(0xFFFF0000u), 0x00000000},
    };
    move.calls = 0;
    bof3::i32 calls = 0;
    for (const auto& item : cases) {
        RockCollision::PointQuery edge{};
        edge.x = item.x;
        edge.y = item.y;
        edge.direction = item.direction;
        move.result = (calls & 1) == 0;
        CHECK(rules.blocked_at_edge(rules.context, edge, rules) == move.result);
        CHECK(move.x == item.expected_x);
        CHECK(move.y == item.expected_y);
        CHECK(move.calls == ++calls);
    }
}

TEST_CASE("RockCollision hit rule preserves lookup, signalling and callback order") {
    RockCollision rules{};
    struct Trace {
        bof3::i32 actor_result{-1};
        bof3::i32 party_result{-1};
        bof3::i32 actor_calls{}, party_calls{};
        bof3::i32 actor_x{}, actor_y{}, actor_reach{};
        bof3::i32 party_x{}, party_y{}, party_reach{};
        bof3::i32 actor_slot{}, party_slot{};
        bof3::i32 actor_signal_calls{}, party_signal_calls{};
        std::string events;

        bof3::i32 find_actor(bof3::i32 x, bof3::i32 y, bof3::i32 reach) {
            actor_x = x;
            actor_y = y;
            actor_reach = reach;
            ++actor_calls;
            events.push_back('f');
            return actor_result;
        }

        void signal_actor(bof3::i32 slot) {
            actor_slot = slot;
            ++actor_signal_calls;
            events.push_back('a');
        }

        bof3::i32 find_party(bof3::i32 x, bof3::i32 y, bof3::i32 reach) {
            party_x = x;
            party_y = y;
            party_reach = reach;
            ++party_calls;
            events.push_back('p');
            return party_result;
        }

        void signal_party(bof3::i32 slot) {
            party_slot = slot;
            ++party_signal_calls;
            events.push_back('s');
        }

        void set_mode_end() { events.push_back('e'); }
        void anim_step_loop() { events.push_back('l'); }
        void set_draw_mode() { events.push_back('d'); }
    };
    Trace trace;
    RockCollision::HitQuery query{};
    query.x = 0x00123456;
    query.y = static_cast<bof3::i32>(0xFFEDCBA9u);
    query.context = &trace;
    query.find_actor = &hook_find_actor<Trace>;
    query.signal_actor = &hook_signal_actor<Trace>;
    query.find_party = &hook_find_party<Trace>;
    query.signal_party = &hook_signal_party<Trace>;
    query.set_mode_end = &hook_set_mode_end<Trace>;
    query.anim_step_loop = &hook_anim_step_loop<Trace>;
    query.set_draw_mode = &hook_set_draw_mode<Trace>;

    trace = {};
    trace.actor_result = 5;
    CHECK(rules.rock_hit(rules.context, query));
    CHECK(trace.events == "faeld");
    CHECK(trace.actor_calls == 1);
    CHECK(trace.party_calls == 0);
    CHECK(trace.actor_x == 0x00123456);
    CHECK(trace.actor_y == static_cast<bof3::i32>(0xFFEDCBA9u));
    CHECK(trace.actor_reach == 0);
    CHECK(trace.actor_slot == 5);
    CHECK(trace.actor_signal_calls == 1);

    trace = {};
    trace.actor_result = -1;
    trace.party_result = 3;
    CHECK(rules.rock_hit(rules.context, query));
    CHECK(trace.events == "fpseld");
    CHECK(trace.actor_signal_calls == 0);
    CHECK(trace.party_slot == 3);
    CHECK(trace.party_signal_calls == 1);
    CHECK(trace.party_x == 0x00123456);
    CHECK(trace.party_reach == 0);

    trace = {};
    trace.actor_result = -1;
    trace.party_result = 0;
    CHECK(rules.rock_hit(rules.context, query));
    CHECK(trace.events == "fpeld");
    CHECK(trace.party_signal_calls == 0);

    trace = {};
    trace.actor_result = -1;
    trace.party_result = -1;
    CHECK_FALSE(rules.rock_hit(rules.context, query));
    CHECK(trace.events == "fp");
    CHECK(trace.actor_signal_calls == 0);
    CHECK(trace.party_signal_calls == 0);

    // A native lookup returns a signed byte. Other worlds can use larger IDs.
    for (bof3::i32 id : {255, 256, 4096}) {
        trace = {};
        trace.actor_result = id;
        CHECK(rules.rock_hit(rules.context, query));
        CHECK(trace.actor_slot == id);
        CHECK(trace.events == "faeld");
        trace = {};
        trace.party_result = id;
        CHECK(rules.rock_hit(rules.context, query));
        CHECK(trace.party_slot == id);
        CHECK(trace.events == "fpseld");
    }
    trace = {};
    trace.actor_result = provider_slot(0xFF);
    trace.party_result = 2;
    CHECK(rules.rock_hit(rules.context, query));
    CHECK(trace.events == "fpseld");
    CHECK(trace.actor_signal_calls == 0);
    CHECK(trace.party_slot == 2);

    trace = {};
    trace.actor_result = provider_slot(0x100);
    CHECK(rules.rock_hit(rules.context, query));
    CHECK(trace.events == "faeld");
    CHECK(trace.actor_slot == 0);

    trace = {};
    trace.actor_result = -1;
    trace.party_result = provider_slot(0xFF);
    CHECK_FALSE(rules.rock_hit(rules.context, query));
    CHECK(trace.events == "fp");

    trace = {};
    trace.actor_result = -1;
    trace.party_result = provider_slot(0x100);
    CHECK(rules.rock_hit(rules.context, query));
    CHECK(trace.events == "fpeld");
    CHECK(trace.party_signal_calls == 0);
}

TEST_CASE("RockCollision projectile hit gates height and cell-code probes in order") {
    RockCollision rules{};
    struct Trace {
        bof3::i32 actor_result{-1};
        bof3::i32 height_result{0};
        bof3::i32 code_result{0};
        bof3::i32 actor_calls{}, height_calls{}, code_calls{};
        bof3::i32 actor_x{}, actor_y{}, actor_reach{};
        bof3::i32 height_x{}, height_y{};
        bof3::i32 code_x{}, code_y{};
        bof3::i32 actor_slot{}, actor_signal_calls{};
        std::string events;

        bof3::i32 find_actor(bof3::i32 x, bof3::i32 y, bof3::i32 reach) {
            actor_x = x;
            actor_y = y;
            actor_reach = reach;
            ++actor_calls;
            events.push_back('f');
            return actor_result;
        }

        void signal_actor(bof3::i32 slot) {
            actor_slot = slot;
            ++actor_signal_calls;
            events.push_back('a');
        }

        bof3::i32 height(bof3::i32 x, bof3::i32 y) {
            height_x = x;
            height_y = y;
            ++height_calls;
            events.push_back('h');
            return height_result;
        }

        bof3::i32 code(bof3::i32 x, bof3::i32 y) {
            code_x = x;
            code_y = y;
            ++code_calls;
            events.push_back('c');
            return code_result;
        }
    };
    Trace trace;
    RockCollision::ProjectileQuery query{};
    query.x = static_cast<bof3::i32>(0x80008000u);
    query.y = 0x7FFF7FFF;
    query.leader_z = 10;
    query.context = &trace;
    query.find_actor = &hook_find_actor<Trace>;
    query.signal_actor = &hook_signal_actor<Trace>;
    query.height_sample = &hook_height<Trace>;
    query.cell_code = &hook_code<Trace>;

    trace = {};
    trace.actor_result = 2;
    CHECK(rules.projectile_hit(rules.context, query));
    CHECK(trace.events == "fa");
    CHECK(trace.actor_slot == 2);
    CHECK(trace.actor_x == static_cast<bof3::i32>(0x80008000u));
    CHECK(trace.actor_y == 0x7FFF7FFF);
    CHECK(trace.actor_reach == 0);
    CHECK(trace.height_calls == 0);
    CHECK(trace.code_calls == 0);

    trace = {};
    trace.actor_result = 511;
    CHECK(rules.projectile_hit(rules.context, query));
    CHECK(trace.actor_slot == 511);
    CHECK(trace.events == "fa");

    trace = {};
    query.leader_z = 70000;
    trace.height_result = 70065;
    CHECK(rules.projectile_hit(rules.context, query));
    CHECK(trace.events == "fh");

    // Height above leader + 64 hits before any cell-code read.
    trace = {};
    trace.actor_result = provider_slot(0xFF);
    query.leader_z = 10;
    trace.height_result = 75;
    CHECK(rules.projectile_hit(rules.context, query));
    CHECK(trace.events == "fh");
    CHECK(trace.actor_signal_calls == 0);
    CHECK(trace.height_x == static_cast<bof3::i32>(0x80008000u));
    CHECK(trace.height_y == 0x7FFF7FFF);
    CHECK(trace.code_calls == 0);

    // Equal height does not hit; the narrowed cell coordinates decide.
    trace = {};
    trace.actor_result = provider_slot(0x1FF);
    query.leader_z = 10;
    trace.height_result = 74;
    trace.code_result = 0x11;
    CHECK(rules.projectile_hit(rules.context, query));
    CHECK(trace.events == "fhc");
    CHECK(trace.actor_signal_calls == 0);
    CHECK(trace.code_x == -32768);
    CHECK(trace.code_y == 32767);

    // Only the low cell-code byte is compared with 0x11.
    for (const bof3::i32 code : {0x11, 0x111, 0x10, 0xF1, 0x1F0, 0}) {
        trace = {};
        trace.actor_result = -1;
        trace.height_result = 74;
        trace.code_result = code;
        CHECK(rules.projectile_hit(rules.context, query) == ((code & 0xFF) == 0x11));
        CHECK(trace.events == "fhc");
    }

    // Signed 16-bit leader height boundary around +64.
    trace = {};
    trace.actor_result = -1;
    query.leader_z = 32700;
    trace.height_result = 32767;
    trace.code_result = 0;
    CHECK(rules.projectile_hit(rules.context, query));
    CHECK(trace.events == "fh");
    trace = {};
    trace.actor_result = -1;
    trace.height_result = 32764;
    trace.code_result = 0;
    CHECK_FALSE(rules.projectile_hit(rules.context, query));
    CHECK(trace.events == "fhc");
    trace = {};
    trace.actor_result = -1;
    query.leader_z = -32768;
    trace.height_result = -32703;
    trace.code_result = 0;
    CHECK(rules.projectile_hit(rules.context, query));
    CHECK(trace.events == "fh");
    trace = {};
    trace.actor_result = -1;
    trace.height_result = -32704;
    trace.code_result = 0;
    CHECK_FALSE(rules.projectile_hit(rules.context, query));
    CHECK(trace.events == "fhc");
}

} // namespace
