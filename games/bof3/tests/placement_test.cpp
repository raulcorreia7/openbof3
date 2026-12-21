#include <bof3/placement.hpp>
#include <bof3/types.hpp>

#include <array>
#include <doctest/doctest.h>
#include <iterator>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

using bof3::PlacementRules;
using Ints = std::vector<bof3::i32>;
using Coords = std::vector<std::pair<bof3::i32, bof3::i32>>;
using StepCall = std::array<bof3::i32, 3>;
using Steps = std::vector<StepCall>;
using CellTestCall = std::array<bof3::i32, 5>;
using CellTestCalls = std::vector<CellTestCall>;

constexpr bof3::i32 bits(bof3::u32 value) noexcept {
    return static_cast<bof3::i32>(value);
}

template <class Context> bof3::i32 hook_cell_code(void* context, bof3::i32 cell_x, bof3::i32 cell_y) {
    return static_cast<Context*>(context)->cell_code(cell_x, cell_y);
}

template <class Context>
bof3::i32 hook_cell_test(void* context, bof3::i32 pos_x, bof3::i32 pos_y, bof3::i32 flag, bof3::i32 wanted_code,
                         bof3::u8 mask_cells) {
    return static_cast<Context*>(context)->cell_test(pos_x, pos_y, flag, wanted_code, mask_cells);
}

template <class Context> bof3::i32 hook_height_read(void* context, bof3::i32 pos_x, bof3::i32 pos_y) {
    return static_cast<Context*>(context)->height_read(pos_x, pos_y);
}

template <class Context>
PlacementRules::HeightStep hook_height_step(void* context, bof3::i32 pos_x, bof3::i32 pos_y, bof3::u32 direction) {
    return static_cast<Context*>(context)->height_step(pos_x, pos_y, direction);
}

template <class Context> bof3::i32 hook_find_actor(void* context, bof3::i32 pos_x, bof3::i32 pos_y, bof3::i32 mode) {
    return static_cast<Context*>(context)->find_actor(pos_x, pos_y, mode);
}

template <class Context> bof3::i32 hook_actor_height(void* context) {
    return static_cast<Context*>(context)->actor_height();
}

template <class Context> void hook_set_actor_height(void* context, bof3::i32 height) {
    static_cast<Context*>(context)->set_actor_height(height);
}

template <class Context> bof3::i32 hook_field_flags(void* context) {
    return static_cast<Context*>(context)->field_flags();
}

struct MapScript {
    Ints results;
    bof3::usize next{};
    Coords calls;

    bof3::i32 cell_code(bof3::i32 x, bof3::i32 y) {
        calls.emplace_back(x, y);
        const bof3::i32 value = next < results.size() ? results[next] : 0;
        ++next;
        return value;
    }
};

struct MapRuleProbe {
    bof3::i32 wanted{};
    bof3::i32 mask{};
    bof3::i32 flag{};
    bof3::u8 narrow_value{};
    bof3::i32 wide_value{};
    bof3::i32 narrow_calls{};
    bof3::i32 wide_calls{};
};

struct PlacementRuleProbe {
    bof3::i32 narrow_result{};
    bof3::i32 wide_result{};
    bof3::i32 narrow_calls{};
    bof3::i32 wide_calls{};
};

struct PlacementScript {
    Ints cell_test_results;
    bof3::usize cell_test_next{};
    CellTestCalls cell_test_calls;
    bof3::i32 field_flag{};
    bof3::i32 field_reads{};

    std::vector<PlacementRules::HeightStep> step_results;
    bof3::usize step_next{};
    Steps step_calls;

    bof3::i32 height_result{};
    bof3::i32 height_reads{};

    bof3::i32 find_result{-1};
    Ints find_modes;
    Ints find_observed_heights;
    bof3::i32 actor_height_value{100};
    Ints actor_height_sets;

    bool blocked_result{};
    bof3::i32 blocked_calls{};
    Ints blocked_flags;
    std::string events;

    static bof3::i32 cell_code(bof3::i32, bof3::i32) { return 0; }

    bof3::i32 cell_test(bof3::i32 pos_x, bof3::i32 pos_y, bof3::i32 flag, bof3::i32 wanted_code, bof3::u8 mask_cells) {
        cell_test_calls.push_back({wanted_code, static_cast<bof3::i32>(mask_cells), pos_x, pos_y, flag});
        events.push_back('c');
        const bof3::i32 value = cell_test_next < cell_test_results.size() ? cell_test_results[cell_test_next] : 1;
        ++cell_test_next;
        return value;
    }

    bof3::i32 field_flags() {
        ++field_reads;
        events.push_back('f');
        return field_flag;
    }

    PlacementRules::HeightStep height_step(bof3::i32 x, bof3::i32 y, bof3::u32 direction) {
        step_calls.push_back({x, y, static_cast<bof3::i32>(direction)});
        events.push_back('s');
        const auto value = step_next < step_results.size() ? step_results[step_next] : PlacementRules::HeightStep{};
        ++step_next;
        return value;
    }

    bof3::i32 height_read(bof3::i32, bof3::i32) {
        ++height_reads;
        events.push_back('h');
        return height_result;
    }

    bof3::i32 find_actor(bof3::i32, bof3::i32, bof3::i32 mode) {
        find_modes.push_back(mode);
        find_observed_heights.push_back(actor_height_value);
        events.push_back('n');
        return find_result;
    }

    bof3::i32 actor_height() {
        events.push_back('a');
        return actor_height_value;
    }

    void set_actor_height(bof3::i32 height) {
        actor_height_sets.push_back(height);
        actor_height_value = static_cast<bof3::i16>(height);
        events.push_back('z');
    }
};

bool scripted_blocked(const PlacementRules::PlacementQuery& query, const PlacementRules&) noexcept {
    auto* script = static_cast<PlacementScript*>(query.context);
    ++script->blocked_calls;
    script->blocked_flags.push_back(query.probe_flag);
    script->events.push_back('b');
    return script->blocked_result;
}

void use_scripted_blocked(PlacementRules& rules) noexcept {
    rules.cells_blocked = &scripted_blocked;
}

template <class Context> PlacementRules::MapCellsQuery map_query(Context& context) {
    PlacementRules::MapCellsQuery query{};
    query.context = &context;
    query.cell_code = &hook_cell_code<Context>;
    return query;
}

template <class Context> PlacementRules::PlacementQuery placement_query(Context& context) {
    PlacementRules::PlacementQuery query{};
    query.context = &context;
    query.cell_test_corners = &hook_cell_test<Context>;
    query.height_read = &hook_height_read<Context>;
    query.height_step = &hook_height_step<Context>;
    query.find_actor = &hook_find_actor<Context>;
    query.actor_height = &hook_actor_height<Context>;
    query.set_actor_height = &hook_set_actor_height<Context>;
    query.field_flags = &hook_field_flags<Context>;
    return query;
}

template <class Context>
PlacementRules::MapCellsQuery map_query(Context& context, bof3::i32 pos_x, bof3::i32 pos_y, bof3::i32 flag,
                                        bof3::i32 wanted, bof3::u8 mask) {
    auto query = map_query(context);
    query.pos_x = pos_x;
    query.pos_y = pos_y;
    query.flag = flag;
    query.wanted_code = wanted;
    query.mask_cells = mask;
    return query;
}

template <class Context>
PlacementRules::PlacementQuery placement_query(Context& context, bof3::i32 pos_x, bof3::i32 pos_y,
                                               bof3::i32 probe_flag = 0, bof3::i32 probe_range = 0) {
    auto query = placement_query(context);
    query.pos_x = pos_x;
    query.pos_y = pos_y;
    query.probe_flag = probe_flag;
    query.probe_range = probe_range;
    return query;
}

struct ComparisonModel {
    bof3::u32 flags{};
    bof3::i32 actor_z{100};
    bool active{};

    static bof3::u8 model_cell(bof3::i32 cell_x, bof3::i32 cell_y) {
        const bof3::u32 x = static_cast<bof3::u16>(static_cast<bof3::i16>(cell_x));
        const bof3::u32 y = static_cast<bof3::u16>(static_cast<bof3::i16>(cell_y));
        const bof3::u32 h = ((x >> 2) * 37u + (y >> 2) * 101u + ((x >> 2) >> 3) + ((y >> 2) >> 3)) & 0xFFFFu;
        switch (h % 8u) {
        case 0:
            return 0x10;
        case 1:
            return 0x20;
        case 2:
            return 0x30;
        case 3:
            return 0x40;
        case 4:
            return 0x50;
        case 5:
            return 0x80;
        case 6:
            return 0xE0;
        default:
            return 0xF0;
        }
    }

    static bof3::i32 cell_code(bof3::i32 cell_x, bof3::i32 cell_y) {
        return model_cell(static_cast<bof3::i16>(cell_x), static_cast<bof3::i16>(cell_y));
    }

    static bof3::i32 cell_test(bof3::i32 pos_x, bof3::i32 pos_y, bof3::i32 flag, bof3::i32 wanted_code,
                               bof3::u8 mask_cells) {
        const auto x =
            static_cast<bof3::u16>(static_cast<bof3::i16>((static_cast<bof3::u32>(pos_x) >> 16) + (flag != 0 ? 1 : 0)));
        const auto y =
            static_cast<bof3::u16>(static_cast<bof3::i16>((static_cast<bof3::u32>(pos_y) >> 16) + (flag != 0 ? 2 : 0)));
        const auto wanted = static_cast<bof3::u8>(static_cast<bof3::u32>(wanted_code) & 0xFFu);
        const bof3::u32 h = static_cast<bof3::u32>(x) * 13u + static_cast<bof3::u32>(y) * 29u +
                            static_cast<bof3::u32>(wanted) + (mask_cells != 0 ? 7u : 0u) +
                            ((static_cast<bof3::u32>(pos_x) & 0x8000u) != 0u ? 3u : 0u) +
                            ((static_cast<bof3::u32>(pos_y) & 0x8000u) != 0u ? 5u : 0u);
        if ((h % 23u) == 0u) return 0;
        return 1;
    }

    static bof3::i32 height_read(bof3::i32 x, bof3::i32 y) {
        const bof3::u32 ux = (static_cast<bof3::u32>(x) >> 16) & 0xFFFFu;
        const bof3::u32 uy = (static_cast<bof3::u32>(y) >> 16) & 0xFFFFu;
        return static_cast<bof3::i16>(static_cast<bof3::i32>((ux * 17u + uy * 31u) % 401u) - 200);
    }

    PlacementRules::HeightStep height_step(bof3::i32 x, bof3::i32 y, bof3::u32 mode) {
        const bof3::u32 ux = (static_cast<bof3::u32>(x) >> 16) & 0xFFFFu;
        const bof3::u32 uy = (static_cast<bof3::u32>(y) >> 16) & 0xFFFFu;
        const bof3::u32 frac = static_cast<bof3::u32>(x) & 0xFFFFu;
        const bof3::u32 sum =
            ux * 23u + uy * 47u + mode * 11u + (frac >> 8) * 3u + ((frac & 0x8000u) != 0 ? 1u : 0u) + (uy & 1u);
        const bof3::u32 h = sum % 97u;
        active = (h % 5u) == 0u;
        const bof3::i32 height =
            (h % 3u) == 0u ? 0x41 + static_cast<bof3::i32>(h % 7u) : static_cast<bof3::i32>(h % 64u);
        return {height, active};
    }

    bof3::i32 find_actor(bof3::i32 pos_x, bof3::i32 pos_y, bof3::i32 mode) const {
        bof3::u32 h = ((static_cast<bof3::u32>(pos_x) >> 16) * 19u + (static_cast<bof3::u32>(pos_y) >> 16) * 43u +
                       static_cast<bof3::u32>(mode) * 7u + static_cast<bof3::u32>(actor_z) * 5u) &
                      0xFFFFu;
        h %= 3u;
        if (h == 0u) return -1;
        return static_cast<bof3::i32>(static_cast<bof3::i8>(h - 1u));
    }

    bof3::i32 actor_height() const { return actor_z; }
    void set_actor_height(bof3::i32 height) { actor_z = static_cast<bof3::i16>(height); }
    bof3::i32 field_flags() const { return static_cast<bof3::i32>(flags); }
};

struct ComparisonCase {
    bof3::u32 x, y;
    bof3::i32 flag, wanted, probe_flag;
    bof3::i32 field_flag, placement_result;
    bof3::i16 range;
    bof3::u8 mask, map_result;
};

// Recorded from the pinned b052e6127e game_placement_test.c with the model callbacks below.
constexpr ComparisonCase kComparison[] = {
    {0x00020000u, 0x00030000u, 0, 0x10, 0x000, 0, 1, 0, 0, 1},
    {0x00028000u, 0x00038000u, 1, 0x00, 0x001, 1, 0, 0, 0, 0},
    {0x00020001u, 0x00030001u, 0, 0x10, 0x100, 0, 1, 200, 1, 0},
    {0x00028000u, 0x00030000u, 1, 0x00, 0x101, 1, 1, -200, 1, 0},
    {0x00020000u, 0x00038000u, 0, 0x10, 0x000, 1, 1, 100, 0, 0},
    {0x0002FFFFu, 0x0003FFFFu, 1, 0x00, 0x001, 0, 1, -100, 0, 0},
    {0xFFFF0000u, 0xFFFF0000u, 0, 0x50, 0x000, 0, 1, 32767, 0, 1},
    {0xFFFE8000u, 0xFFFD8000u, 1, 0x40, 0x001, 1, 1, -32768, 1, 0},
    {0x7FFF0000u, 0x80000000u, 0, 0x30, 0x100, 0, 0, 0, 0, 1},
    {0x7FFF8000u, 0x7FFF8000u, 1, 0x40, 0x101, 1, 1, 193, 0, 0},
    {0x00000000u, 0x00000000u, 0, 0x10, 0x000, 0, 1, -193, 1, 1},
    {0x00008000u, 0x00000000u, 1, 0x00, 0x001, 1, 1, -192, 1, 0},
    {0x00000000u, 0x00008000u, 0, 0x10, 0x100, 0, 1, 192, 0, 1},
    {0x00000001u, 0x00000000u, 1, 0x00, 0x101, 1, 1, -1, 0, 0},
    {0x00000000u, 0x00000001u, 0, 0x10, 0x000, 0, 1, 1, 0, 1},
    {0x00018000u, 0x00028000u, 1, 0x00, 0x001, 1, 1, 128, 0, 0},
    {0xFFFF8000u, 0x00008000u, 0, 0x30, 0x000, 0, 1, -128, 1, 0},
    {0x00018000u, 0xFFFF8000u, 1, 0x20, 0x100, 1, 1, 0, 1, 0},
    {0x12348000u, 0x45678000u, 0, 0x30, 0x101, 0, 1, 42, 0, 0},
    {0x12340000u, 0x45670000u, 1, 0x20, 0x000, 1, 1, -42, 0, 0},
    {0x92340000u, 0x95670000u, 0, 0x30, 0x001, 0, 1, 0, 0, 1},
    {0x00028000u, 0x00030000u, 1, 0x00, 0x101, 1, 1, 0, 0, 0},
    {0x00020000u, 0x00038000u, 0, 0x10, 0x000, 0, 1, 0, 1, 0},
    {0x00028000u, 0x00038000u, 1, 0x00, 0x001, 1, 0, 0, 1, 0},
    {0x00010000u, 0x00010000u, 1, 0x10, 0x001, 0, 1, 0, 0, 1},
    {0x00018000u, 0x00010000u, 0, 0x00, 0x101, 1, 1, 0, 0, 0},
    {0x00018000u, 0x00018000u, 1, 0x10, 0x001, 0, 1, 0, 0, 1},
    {0x00010000u, 0x00018000u, 0, 0x00, 0x101, 1, 1, 0, 0, 0},
};

TEST_CASE("PlacementRules defaults are valid and nested rules remain replaceable") {
    PlacementRules rules;
    REQUIRE(rules.valid());
    CHECK(rules.test_map_cells != nullptr);
    CHECK(rules.map_cells_narrow != nullptr);
    CHECK(rules.map_cells_wide != nullptr);
    CHECK(rules.test_placement != nullptr);
    CHECK(rules.cells_blocked != nullptr);
    CHECK(rules.placement_narrow != nullptr);
    CHECK(rules.placement_wide != nullptr);

    MapRuleProbe map_probe{};
    map_probe.narrow_value = 0x34;
    map_probe.wide_value = 0x123;
    rules.map_cells_narrow = [](const PlacementRules::MapCellsQuery& query,
                                const PlacementRules&) noexcept -> bof3::u8 {
        auto* probe = static_cast<MapRuleProbe*>(query.context);
        ++probe->narrow_calls;
        probe->wanted = query.wanted_code;
        probe->mask = query.mask_cells;
        probe->flag = query.flag;
        return probe->narrow_value;
    };
    rules.map_cells_wide = [](const PlacementRules::MapCellsQuery& query, const PlacementRules&) noexcept -> bof3::i32 {
        auto* probe = static_cast<MapRuleProbe*>(query.context);
        ++probe->wide_calls;
        probe->wanted = query.wanted_code;
        probe->mask = query.mask_cells;
        probe->flag = query.flag;
        return probe->wide_value;
    };
    PlacementRules::MapCellsQuery map_query_state{};
    map_query_state.context = &map_probe;
    map_query_state.wanted_code = 0x1AB;
    map_query_state.mask_cells = 3;
    CHECK(rules.test_map_cells(map_query_state, rules) == 0x34);
    CHECK(map_probe.narrow_calls == 1);
    CHECK(map_probe.wide_calls == 0);
    CHECK(map_probe.wanted == 0xAB);
    CHECK(map_probe.mask == 3);
    CHECK(map_probe.flag == 0);
    map_query_state.flag = 7;
    CHECK(rules.test_map_cells(map_query_state, rules) == 0x23);
    CHECK(map_probe.narrow_calls == 1);
    CHECK(map_probe.wide_calls == 1);
    CHECK(map_probe.flag == 7);

    PlacementRuleProbe placement_probe{};
    placement_probe.narrow_result = 0x1AB;
    placement_probe.wide_result = 0x1CD;
    rules.placement_narrow = [](const PlacementRules::PlacementQuery& query,
                                const PlacementRules&) noexcept -> bof3::i32 {
        auto* probe = static_cast<PlacementRuleProbe*>(query.context);
        ++probe->narrow_calls;
        return probe->narrow_result;
    };
    rules.placement_wide = [](const PlacementRules::PlacementQuery& query,
                              const PlacementRules&) noexcept -> bof3::i32 {
        auto* probe = static_cast<PlacementRuleProbe*>(query.context);
        ++probe->wide_calls;
        return probe->wide_result;
    };
    PlacementRules::PlacementQuery placement_state{};
    placement_state.context = &placement_probe;
    for (const auto probe_flag : {0, 0x100, 0x200}) {
        placement_state.probe_flag = probe_flag;
        CHECK(rules.test_placement(placement_state, rules) == 0xAB);
    }
    CHECK(placement_probe.narrow_calls == 3);
    CHECK(placement_probe.wide_calls == 0);
    placement_state.probe_flag = 0x101;
    CHECK(rules.test_placement(placement_state, rules) == 0xCD);
    CHECK(placement_probe.narrow_calls == 3);
    CHECK(placement_probe.wide_calls == 1);

    // Empty queries and missing callbacks fail closed without dereferencing.
    PlacementRules defaults;
    PlacementRules::MapCellsQuery empty_map{};
    CHECK(defaults.test_map_cells(empty_map, defaults) == 0);
    PlacementRules::PlacementQuery empty_placement{};
    CHECK(defaults.test_placement(empty_placement, defaults) == 1);
    CHECK(defaults.cells_blocked(empty_placement, defaults));

    void (*const invalidations[])(PlacementRules&) = {
        [](PlacementRules& r) { r.test_map_cells = nullptr; }, [](PlacementRules& r) { r.map_cells_narrow = nullptr; },
        [](PlacementRules& r) { r.map_cells_wide = nullptr; }, [](PlacementRules& r) { r.test_placement = nullptr; },
        [](PlacementRules& r) { r.cells_blocked = nullptr; },  [](PlacementRules& r) { r.placement_narrow = nullptr; },
        [](PlacementRules& r) { r.placement_wide = nullptr; },
    };
    for (const auto invalidate : invalidations) {
        PlacementRules invalid;
        invalidate(invalid);
        CHECK_FALSE(invalid.valid());
    }
}

TEST_CASE("PlacementRules map cells preserve narrow and wide reads, masks and boundaries") {
    PlacementRules rules;
    MapScript script;

    auto run = [&](bof3::i32 flag, bof3::i32 x, bof3::i32 y, bof3::i32 wanted, bof3::u8 mask, Ints results) {
        script = {};
        script.results = std::move(results);
        return rules.test_map_cells(map_query(script, x, y, flag, wanted, mask), rules);
    };
    auto narrow = [&](bof3::i32 x, bof3::i32 y, bof3::i32 wanted, bof3::u8 mask, Ints results) {
        return run(0, x, y, wanted, mask, std::move(results));
    };
    auto wide = [&](bof3::i32 x, bof3::i32 y, bof3::i32 wanted, bof3::u8 mask, Ints results) {
        return run(1, x, y, wanted, mask, std::move(results));
    };

    CHECK(narrow(0x00028000, 0x00038000, 0x12, 0, {0x12, 0x12, 0x10, 0x12}) == 0);
    CHECK(script.calls == std::vector<std::pair<bof3::i32, bof3::i32>>{{2, 3}, {3, 3}, {2, 4}, {3, 4}});
    CHECK(narrow(0x00028000, 0x00038000, 0x12, 0, {0x12, 0x12, 0x12, 0x10}) == 0);
    CHECK(narrow(0x00028000, 0x00038000, 0x12, 0, {0x12, 0x12, 0x12, 0x12}) == 1);
    CHECK(narrow(0x00028000, 0x00038000, 0x12, 0, {0x13, 0x12, 0x12, 0x12}) == 0);
    CHECK(narrow(0x00028000, 0x00038000, 0x12, 0, {0x12, 0x11, 0x12, 0x12}) == 0);

    // Any low fraction bit, not only 0x8000, selects the neighbour checks.
    CHECK(narrow(0x00020001, 0x00030000, 0x12, 0, {0x12, 0x11, 0, 0}) == 0);
    CHECK(narrow(0x00020001, 0x00030000, 0x12, 0, {0x12, 0x12, 0, 0}) == 1);
    CHECK(script.calls.size() == 4);
    CHECK(narrow(0x00020000, 0x00030001, 0x12, 0, {0x12, 0, 0x13, 0}) == 0);
    CHECK(narrow(0x00020000, 0x00030001, 0x12, 0, {0x12, 0, 0x12, 0}) == 1);

    CHECK(narrow(0x00020000, 0x00030001, 0x10, 1, {0x1E, 0, 0x1F, 0}) == 1);
    CHECK(narrow(0x00020000, 0x00030001, 0x11, 1, {0x1E, 0, 0x1F, 0}) == 0);
    CHECK(narrow(-65536, 0x00030000, 0x12, 0, {0x12, 0, 0, 0}) == 1);
    CHECK(script.calls == std::vector<std::pair<bof3::i32, bof3::i32>>{{-1, 3}, {0, 3}, {-1, 4}, {0, 4}});
    CHECK(narrow(0x7FFF0000, 0x00030000, 0x12, 0, {0x12, 0, 0, 0}) == 1);
    CHECK(script.calls == std::vector<std::pair<bof3::i32, bof3::i32>>{{32767, 3}, {32768, 3}, {32767, 4}, {32768, 4}});

    CHECK(wide(0x00020001, 0x00030001, 0x12, 0, {0x12, 0x12, 0x12, 0x12}) == 1);
    CHECK(script.calls == std::vector<std::pair<bof3::i32, bof3::i32>>{{2, 3}, {3, 3}, {2, 4}, {3, 4}});
    CHECK(wide(0x00020001, 0x00030001, 0x12, 0, {0x13, 0x12, 0x12, 0x12}) == 0);
    CHECK(script.calls.size() == 4);
    CHECK(wide(0x00020001, 0x00030001, 0x12, 0, {0x12, 0x13, 0x12, 0x12}) == 0);
    CHECK(script.calls.size() == 4);
    CHECK(wide(0x00020001, 0x00030001, 0x12, 0, {0x12, 0x12, 0x13, 0x12}) == 0);
    CHECK(script.calls.size() == 4);
    CHECK(wide(0x00020001, 0x00030001, 0x12, 0, {0x12, 0x12, 0x12, 0x13}) == 0);
    CHECK(script.calls.size() == 4);
    CHECK(wide(0x00020001, 0x00030001, 0x10, 1, {0x1E, 0x1F, 0x1E, 0x1F}) == 1);
    CHECK(wide(0x00020001, 0x00030001, 0x12, 1, {0x1E, 0x2F, 0x1E, 0x1F}) == 0);

    CHECK(wide(0x00020000, 0x00030001, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x12, 0x12}) == 1);
    CHECK(script.calls == std::vector<std::pair<bof3::i32, bof3::i32>>{{2, 3}, {3, 3}, {2, 4}, {3, 4}, {1, 3}, {1, 4}});
    CHECK(wide(0x00020000, 0x00030001, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x13, 0x12}) == 0);
    CHECK(wide(0x00020000, 0x00030001, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x12, 0x13}) == 0);

    CHECK(wide(0x00020001, 0x00030000, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x12, 0x12}) == 1);
    CHECK(script.calls == std::vector<std::pair<bof3::i32, bof3::i32>>{{2, 3}, {3, 3}, {2, 4}, {3, 4}, {2, 2}, {3, 2}});
    CHECK(wide(0x00020001, 0x00030000, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x13, 0x12}) == 0);
    CHECK(wide(0x00020001, 0x00030000, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x12, 0x13}) == 0);

    CHECK(wide(0x00020000, 0x00030000, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12}) == 1);
    CHECK(script.calls == std::vector<std::pair<bof3::i32, bof3::i32>>{
                              {2, 3}, {3, 3}, {2, 4}, {3, 4}, {1, 3}, {1, 4}, {2, 2}, {3, 2}, {1, 2}});
    CHECK(wide(0x00020000, 0x00030000, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x13}) == 0);
    CHECK(wide(0x00020000, 0x00030000, 0x10, 1, {0x1E, 0x1F, 0x1E, 0x1F, 0x1E, 0x1F, 0x1E, 0x1F, 0x1F}) == 1);
    CHECK(wide(0x00020000, 0x00030000, 0x10, 1, {0x1E, 0x1F, 0x1E, 0x1F, 0x1E, 0x1F, 0x1E, 0x1F, 0x2F}) == 0);

    CHECK(wide(0x7FFF0000, bits(0x80000000u), 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12}) == 1);
    CHECK(script.calls.size() == 9);
    CHECK(script.calls[0] == std::pair<bof3::i32, bof3::i32>{32767, -32768});
    CHECK(script.calls[1] == std::pair<bof3::i32, bof3::i32>{32768, -32768});
    CHECK(script.calls[2] == std::pair<bof3::i32, bof3::i32>{32767, -32767});
    CHECK(script.calls[3] == std::pair<bof3::i32, bof3::i32>{32768, -32767});
    CHECK(script.calls[4] == std::pair<bof3::i32, bof3::i32>{32766, -32768});
    CHECK(script.calls[6] == std::pair<bof3::i32, bof3::i32>{32767, -32769});
    CHECK(script.calls[8] == std::pair<bof3::i32, bof3::i32>{32766, -32769});
}

TEST_CASE("PlacementRules cells blocked probes codes in order and honors field flag branches") {
    PlacementRules rules;
    PlacementScript script;

    auto run = [&](Ints results, bof3::i32 field_flag = 0) {
        script = {};
        script.field_flag = field_flag;
        script.cell_test_results = std::move(results);
        return rules.cells_blocked(placement_query(script, 0x00028001, 0x00038001, 7), rules);
    };
    auto expect_probes = [](const PlacementScript& state, const Ints& wanted, const Ints& masks,
                            bof3::i32 field_reads) {
        REQUIRE(state.cell_test_calls.size() == wanted.size());
        for (bof3::usize i = 0; i < wanted.size(); ++i) {
            CHECK(state.cell_test_calls[i][0] == wanted[i]);
            CHECK(state.cell_test_calls[i][1] == masks[i]);
        }
        CHECK(state.field_reads == field_reads);
        for (const auto& call : state.cell_test_calls) {
            CHECK(call[2] == 0x00028001);
            CHECK(call[3] == 0x00038001);
            CHECK(call[4] == 7);
        }
    };

    CHECK_FALSE(run({}, 0));
    expect_probes(script, {0x30, 0x40, 0x50, 0x80, 0x90, 0xE0, 0xF0, 0x10, 0x11, 0x20, 0xC0, 0xA2},
                  {1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0}, 1);
    CHECK_FALSE(run({}, 1));
    expect_probes(script, {0x30, 0x40, 0x50, 0x80, 0x90, 0xE0, 0xF0, 0x10, 0x20, 0xC0, 0xA2},
                  {1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0}, 1);
    CHECK_FALSE(run({1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1}));
    expect_probes(script, {0x30, 0x40, 0x50, 0x80, 0x90, 0xE0, 0xF0, 0x10, 0x11, 0x20, 0x21, 0xC0, 0xA2},
                  {1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0}, 1);
    CHECK(run({1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0}));
    expect_probes(script, {0x30, 0x40, 0x50, 0x80, 0x90, 0xE0, 0xF0, 0x10, 0x11, 0x20, 0xC0, 0xA0},
                  {1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1}, 1);
    CHECK(run({1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0}));
    expect_probes(script, {0x30, 0x40, 0x50, 0x80, 0x90, 0xE0, 0xF0, 0x10, 0x11, 0x20, 0xC0, 0xA0, 0xA2},
                  {1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 0}, 1);

    struct BlockCase {
        bof3::usize calls;
        Ints results;
        bof3::i32 field_reads; // Negative skips the field-reads assertion.
        bool blocked;
    };
    const BlockCase cases[] = {
        {1, {0}, 0, true},
        {8, {1, 1, 1, 1, 1, 1, 1, 0}, 0, true},
        {9, {1, 1, 1, 1, 1, 1, 1, 1, 0}, 1, true},
        {11, {1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0}, -1, true},
        {13, {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1}, -1, false},
        {1, {0x100}, -1, true},
        {12, {0x101, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1}, -1, false},
    };
    // The low byte of each result decides clear, matching the pinned mask.
    for (const auto& c : cases) {
        CHECK(run(c.results) == c.blocked);
        CHECK(script.cell_test_calls.size() == c.calls);
        if (c.field_reads >= 0) CHECK(script.field_reads == c.field_reads);
    }
}

TEST_CASE("PlacementRules narrow placement preserves half probes, height wrap and actor height swap") {
    PlacementRules rules;
    use_scripted_blocked(rules);
    PlacementScript script;
    auto reset = [&](bof3::i32 x = 0x00020000, bof3::i32 y = 0x00030000, bof3::i32 flag = 0) {
        script = {};
        return placement_query(script, x, y, flag);
    };
    auto query = reset(0x00020001, 0x00030000, 0x100);
    query.probe_range = -5;
    script.blocked_result = true;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.events == "b");
    CHECK(script.blocked_flags == Ints{0});
    CHECK(script.step_calls.empty());
    CHECK(script.height_reads == 0);

    query = reset(0x00020001, 0x00038001, 0x100);
    query.probe_range = -5;
    script.height_result = 0;
    script.find_result = -1;
    script.actor_height_value = 123;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.events == "bssshaznz");
    CHECK(script.blocked_flags == Ints{0});
    CHECK(script.step_calls ==
          Steps{{0x00020001, 0x00038001, 3}, {0x00020001, 0x00038001, 5}, {0x00020001, 0x00038001, 4}});
    CHECK(script.actor_height_sets == Ints{-5, 123});
    CHECK(script.find_observed_heights == Ints{-5});
    CHECK(script.find_modes == Ints{0});
    CHECK(script.actor_height_value == 123);

    query = reset(0x00020001, 0x00030000);
    script.step_results = {{65, true}};
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.events == "bs");
    CHECK(script.height_reads == 0);

    struct StepCase {
        PlacementRules::HeightStep step;
        bof3::i32 result;
    };
    const StepCase step_cases[] = {
        {{65, false}, 0},
        {{64, true}, 0},
        {{0x10041, true}, 1},
        {{-1, true}, 0},
    };
    for (const auto& c : step_cases) {
        query = reset(0x00020001, 0x00030000);
        script.step_results = {c.step};
        CHECK(rules.test_placement(query, rules) == c.result);
    }

    // A y fraction probes down only; an aligned pair skips all step probes.
    query = reset(0x00020000, 0x00030001);
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.step_calls == Steps{{0x00020000, 0x00030001, 5}});
    CHECK(script.events == "bshaznz");

    query = reset();
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.step_calls.empty());
    CHECK(script.events == "bhaznz");

    // Find results other than -1 count as occupied; actor height is restored either way.
    query = reset();
    query.probe_range = 92;
    script.height_result = 100;
    script.find_result = -1;
    script.actor_height_value = 321;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.events == "bhaznz");
    CHECK(script.actor_height_sets == Ints{92, 321});
    CHECK(script.find_modes == Ints{0});
    script.find_result = 0;
    CHECK(rules.test_placement(query, rules) == 1);
    script.find_result = 33;
    CHECK(rules.test_placement(query, rules) == 1);
    script.find_result = -1;
    script.events.clear();
    script.find_modes.clear();
    script.height_result = -100;
    query.probe_range = -293;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.find_modes.empty());
    query.probe_range = -292;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.find_modes == Ints{0});

    query = reset();
    query.probe_range = 193;
    script.height_result = 0;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.find_modes.empty());
    query.probe_range = 192;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.find_modes == Ints{0});

    query = reset();
    constexpr auto kMax = std::numeric_limits<bof3::i32>::max();
    constexpr auto kMin = std::numeric_limits<bof3::i32>::min();
    query.probe_range = kMax;
    script.height_result = kMin;
    CHECK(rules.test_placement(query, rules) == 1);
    query.probe_range = kMin;
    script.height_result = kMax;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.find_modes.empty());
    query.probe_range = 32767;
    script.height_result = -32768;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.find_modes.empty());
    query.probe_range = -32768;
    script.height_result = 0;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.find_modes.empty());
}

TEST_CASE("PlacementRules wide placement preserves every boundary step and fixed-point wrap") {
    PlacementRules rules;
    use_scripted_blocked(rules);
    PlacementScript script;
    auto reset = [&](bof3::i32 x = 0x00020000, bof3::i32 y = 0x00030000, bof3::i32 flag = 0x101) {
        script = {};
        return placement_query(script, x, y, flag);
    };
    auto query = reset();
    constexpr StepCall expected[] = {
        {0x00028000, 0x00038000, 4}, {0x00028000, 0x00030000, 3}, {0x00020000, 0x00038000, 5},
        {0x00018000, 0x00030000, 7}, {0x00018000, 0x00040000, 7}, {0x00028000, 0x00040000, 7},
        {0x00010000, 0x00038000, 1}, {0x00030000, 0x00038000, 1}, {0x00020000, 0x00028000, 1},
        {0x00030000, 0x00028000, 1}, {0x00030000, 0x00038000, 1}, {0x00028000, 0x00020000, 3},
        {0x00028000, 0x00040000, 3}, {0x00018000, 0x00028000, 0},
    };

    script.height_result = 0;
    script.find_result = -1;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.blocked_flags == Ints{1});
    CHECK(script.step_calls.size() == std::size(expected));
    for (bof3::usize i = 0; i < std::size(expected); ++i) {
        CHECK(script.step_calls[i] == expected[i]);
    }
    CHECK(script.events == "b" + std::string(14, 's') + "haznz");
    CHECK(script.find_modes == Ints{1});

    for (bof3::usize blocked_at = 0; blocked_at < std::size(expected); ++blocked_at) {
        query = reset();
        script.step_results.assign(std::size(expected), PlacementRules::HeightStep{});
        script.step_results[blocked_at] = {65, true};
        CHECK(rules.test_placement(query, rules) == 1);
        CHECK(script.step_calls.size() == blocked_at + 1);
        CHECK(script.step_calls.back() == expected[blocked_at]);
        CHECK(script.height_reads == 0);
        CHECK(script.find_modes.empty());
    }

    // Non-blocking height wrap or inactive scratchpad continues.
    query = reset();
    script.step_results.assign(std::size(expected), PlacementRules::HeightStep{0x10041, false});
    script.find_result = 0;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.step_calls.size() == std::size(expected));
    query = reset();
    script.step_results.assign(std::size(expected), PlacementRules::HeightStep{64, true});
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.step_calls.size() == std::size(expected));

    // Fractional positions skip aligned boundary probes but still test placement range.
    query = reset(0x00028000, 0x00038000, 1);
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.step_calls.size() == 3);
    CHECK(script.events == "bssshaznz");
    CHECK(script.height_reads == 1);
    CHECK(script.find_modes == Ints{1});

    query = reset(0x00020000, 0x00038000, 1);
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.step_calls.size() == 8);
    CHECK(script.events == "b" + std::string(8, 's') + "haznz");
    CHECK(script.find_modes == Ints{1});
    for (bof3::usize i = 0; i < 8; ++i) CHECK(script.step_calls[i] == expected[i]);

    query = reset(0x00028000, 0x00030000, 1);
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.step_calls.size() == 8);
    CHECK(script.events == "b" + std::string(8, 's') + "haznz");
    CHECK(script.find_modes == Ints{1});
    for (bof3::usize i = 0; i < 3; ++i) CHECK(script.step_calls[i] == expected[i]);
    CHECK(script.step_calls[3] == StepCall{0x00020000, 0x00028000, 1});
    CHECK(script.step_calls[7] == StepCall{0x00028000, 0x00040000, 3});

    // Both aligned: the final corner probe, then the wide range test.
    query = reset();
    query.probe_range = -92;
    script.height_result = 100;
    script.find_result = -1;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.step_calls.size() == std::size(expected));
    CHECK(script.find_modes == Ints{1});
    CHECK(script.actor_height_sets == Ints{-92, 100});
    query = reset();
    query.probe_range = -293;
    script.height_result = -100;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.step_calls.size() == std::size(expected));
    CHECK(script.find_modes.empty());
    query.probe_range = -292;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.find_modes == Ints{1});
    query = reset();
    query.probe_range = 193;
    script.height_result = 0;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.find_modes.empty());
    query.probe_range = 192;
    script.find_result = 0;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.find_modes == Ints{1});

    // Wrap around the 16-bit Coord integer boundaries.
    query = reset(0x7FFF0000, bits(0x80000000u));
    constexpr StepCall wrapped[] = {
        {0x7FFF8000, bits(0x80008000u), 4},
        {0x7FFF8000, bits(0x80000000u), 3},
        {0x7FFF0000, bits(0x80008000u), 5},
        {0x7FFE8000, bits(0x80000000u), 7},
        {0x7FFE8000, bits(0x80010000u), 7},
        {0x7FFF8000, bits(0x80010000u), 7},
        {0x7FFE0000, bits(0x80008000u), 1},
        {bits(0x80000000u), bits(0x80008000u), 1},
        {0x7FFF0000, 0x7FFF8000, 1},
        {bits(0x80000000u), 0x7FFF8000, 1},
        {bits(0x80000000u), bits(0x80008000u), 1},
        {0x7FFF8000, 0x7FFF0000, 3},
        {0x7FFF8000, bits(0x80010000u), 3},
        {0x7FFE8000, 0x7FFF8000, 0},
    };
    CHECK(rules.test_placement(query, rules) == 0);
    REQUIRE(script.step_calls.size() == std::size(wrapped));
    for (bof3::usize i = 0; i < std::size(wrapped); ++i) CHECK(script.step_calls[i] == wrapped[i]);
}

TEST_CASE("PlacementRules matches pinned game_placement_test comparison data") {
    PlacementRules rules;
    for (const auto& comparison : kComparison) {
        ComparisonModel model;
        model.flags = static_cast<bof3::u32>(comparison.field_flag);
        const auto x = static_cast<bof3::i32>(comparison.x);
        const auto y = static_cast<bof3::i32>(comparison.y);
        const auto map = map_query(model, x, y, comparison.flag, comparison.wanted, comparison.mask);
        CHECK(rules.test_map_cells(map, rules) == comparison.map_result);

        model.actor_z = 100;
        const auto placement = placement_query(model, x, y, comparison.probe_flag, comparison.range);
        CHECK(rules.test_placement(placement, rules) == comparison.placement_result);
        CHECK(model.actor_z == 100);
    }
}

} // namespace
