#include <bof3/placement.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <doctest/doctest.h>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

using PlacementRules = bof3::PlacementRules;

constexpr int bits(std::uint32_t value) noexcept {
    return static_cast<int>(value);
}

template <class Context> int hook_cell_code(void* context, int cell_x, int cell_y) {
    return static_cast<Context*>(context)->cell_code(cell_x, cell_y);
}

template <class Context>
int hook_cell_test(void* context, int pos_x, int pos_y, int flag, int wanted_code, std::uint8_t mask_cells) {
    return static_cast<Context*>(context)->cell_test(pos_x, pos_y, flag, wanted_code, mask_cells);
}

template <class Context> int hook_height_read(void* context, int pos_x, int pos_y) {
    return static_cast<Context*>(context)->height_read(pos_x, pos_y);
}

template <class Context>
PlacementRules::HeightStep hook_height_step(void* context, int pos_x, int pos_y, unsigned direction) {
    return static_cast<Context*>(context)->height_step(pos_x, pos_y, direction);
}

template <class Context> int hook_find_actor(void* context, int pos_x, int pos_y, int mode) {
    return static_cast<Context*>(context)->find_actor(pos_x, pos_y, mode);
}

template <class Context> int hook_actor_height(void* context) {
    return static_cast<Context*>(context)->actor_height();
}

template <class Context> void hook_set_actor_height(void* context, int height) {
    static_cast<Context*>(context)->set_actor_height(height);
}

template <class Context> int hook_field_flags(void* context) {
    return static_cast<Context*>(context)->field_flags();
}

struct MapScript {
    std::vector<int> results;
    std::size_t next{};
    std::vector<std::pair<int, int>> calls;

    int cell_code(int x, int y) {
        calls.emplace_back(x, y);
        const int value = next < results.size() ? results[next] : 0;
        ++next;
        return value;
    }
};

struct MapRuleProbe {
    std::int32_t wanted{};
    int mask{};
    int flag{};
    std::uint8_t narrow_value{};
    std::int32_t wide_value{};
    int narrow_calls{};
    int wide_calls{};
};

struct PlacementRuleProbe {
    std::int32_t narrow_result{};
    std::int32_t wide_result{};
    int narrow_calls{};
    int wide_calls{};
};

struct PlacementScript {
    std::vector<int> cell_test_results;
    std::size_t cell_test_next{};
    std::vector<std::array<int, 5>> cell_test_calls;
    int field_flag{};
    int field_reads{};

    std::vector<PlacementRules::HeightStep> step_results;
    std::size_t step_next{};
    std::vector<std::array<int, 3>> step_calls;

    int height_result{};
    int height_reads{};

    int find_result{-1};
    std::vector<int> find_modes;
    std::vector<int> find_observed_heights;
    int actor_height_value{100};
    std::vector<int> actor_height_sets;

    bool blocked_result{};
    int blocked_calls{};
    std::vector<int> blocked_flags;
    std::string events;

    static int cell_code(int, int) { return 0; }

    int cell_test(int pos_x, int pos_y, int flag, int wanted_code, std::uint8_t mask_cells) {
        cell_test_calls.push_back({wanted_code, static_cast<int>(mask_cells), pos_x, pos_y, flag});
        events.push_back('c');
        const int value = cell_test_next < cell_test_results.size() ? cell_test_results[cell_test_next] : 1;
        ++cell_test_next;
        return value;
    }

    int field_flags() {
        ++field_reads;
        events.push_back('f');
        return field_flag;
    }

    PlacementRules::HeightStep height_step(int x, int y, unsigned direction) {
        step_calls.push_back({x, y, static_cast<int>(direction)});
        events.push_back('s');
        const auto value = step_next < step_results.size() ? step_results[step_next] : PlacementRules::HeightStep{};
        ++step_next;
        return value;
    }

    int height_read(int, int) {
        ++height_reads;
        events.push_back('h');
        return height_result;
    }

    int find_actor(int, int, int mode) {
        find_modes.push_back(mode);
        find_observed_heights.push_back(actor_height_value);
        events.push_back('n');
        return find_result;
    }

    int actor_height() {
        events.push_back('a');
        return actor_height_value;
    }

    void set_actor_height(int height) {
        actor_height_sets.push_back(height);
        actor_height_value = static_cast<std::int16_t>(height);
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

struct ComparisonModel {
    std::uint32_t flags{};
    int actor_z{100};
    bool active{};

    static std::uint8_t model_cell(int cell_x, int cell_y) {
        const auto x = static_cast<std::uint16_t>(static_cast<std::int16_t>(cell_x));
        const auto y = static_cast<std::uint16_t>(static_cast<std::int16_t>(cell_y));
        const unsigned h = (static_cast<unsigned>(x >> 2) * 37u + static_cast<unsigned>(y >> 2) * 101u +
                            static_cast<unsigned>((x >> 2) >> 3) + static_cast<unsigned>((y >> 2) >> 3)) &
                           0xFFFFu;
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

    static int cell_code(int cell_x, int cell_y) {
        return model_cell(static_cast<std::int16_t>(cell_x), static_cast<std::int16_t>(cell_y));
    }

    static int cell_test(int pos_x, int pos_y, int flag, int wanted_code, std::uint8_t mask_cells) {
        const auto x = static_cast<std::uint16_t>(static_cast<std::int16_t>((pos_x >> 16) + (flag != 0 ? 1 : 0)));
        const auto y = static_cast<std::uint16_t>(static_cast<std::int16_t>((pos_y >> 16) + (flag != 0 ? 2 : 0)));
        const auto wanted = static_cast<std::uint8_t>(wanted_code & 0xFF);
        const unsigned h = static_cast<unsigned>(x) * 13u + static_cast<unsigned>(y) * 29u +
                           static_cast<unsigned>(wanted) + (mask_cells != 0 ? 7u : 0u) +
                           ((pos_x & 0x8000) != 0 ? 3u : 0u) + ((pos_y & 0x8000) != 0 ? 5u : 0u);
        if ((h % 23u) == 0u) return 0;
        return 1;
    }

    static int height_read(int x, int y) {
        const unsigned ux = static_cast<unsigned>(x >> 16) & 0xFFFFu;
        const unsigned uy = static_cast<unsigned>(y >> 16) & 0xFFFFu;
        return static_cast<std::int16_t>(static_cast<int>((ux * 17u + uy * 31u) % 401u) - 200);
    }

    PlacementRules::HeightStep height_step(int x, int y, unsigned mode) {
        const unsigned ux = static_cast<unsigned>(x >> 16) & 0xFFFFu;
        const unsigned uy = static_cast<unsigned>(y >> 16) & 0xFFFFu;
        const unsigned frac = static_cast<unsigned>(x) & 0xFFFFu;
        const unsigned sum =
            ux * 23u + uy * 47u + mode * 11u + (frac >> 8) * 3u + ((frac & 0x8000u) != 0 ? 1u : 0u) + (uy & 1u);
        const unsigned h = sum % 97u;
        active = (h % 5u) == 0u;
        const int height = (h % 3u) == 0u ? 0x41 + static_cast<int>(h % 7u) : static_cast<int>(h % 64u);
        return {height, active};
    }

    int find_actor(int pos_x, int pos_y, int mode) const {
        unsigned h = (static_cast<unsigned>(pos_x >> 16) * 19u + static_cast<unsigned>(pos_y >> 16) * 43u +
                      static_cast<unsigned>(mode) * 7u + static_cast<unsigned>(actor_z) * 5u) &
                     0xFFFFu;
        h %= 3u;
        if (h == 0u) return -1;
        return static_cast<int>(static_cast<std::int8_t>(h - 1u));
    }

    int actor_height() const { return actor_z; }
    void set_actor_height(int height) { actor_z = static_cast<std::int16_t>(height); }
    int field_flags() const { return static_cast<int>(flags); }
};

struct ComparisonCase {
    std::uint32_t x, y;
    std::int32_t flag, wanted, probe_flag;
    int field_flag, placement_result;
    std::int16_t range;
    std::uint8_t mask, map_result;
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
                                const PlacementRules&) noexcept -> std::uint8_t {
        auto* probe = static_cast<MapRuleProbe*>(query.context);
        ++probe->narrow_calls;
        probe->wanted = query.wanted_code;
        probe->mask = query.mask_cells;
        probe->flag = query.flag;
        return probe->narrow_value;
    };
    rules.map_cells_wide = [](const PlacementRules::MapCellsQuery& query,
                              const PlacementRules&) noexcept -> std::int32_t {
        auto* probe = static_cast<MapRuleProbe*>(query.context);
        ++probe->wide_calls;
        probe->wanted = query.wanted_code;
        probe->mask = query.mask_cells;
        probe->flag = query.flag;
        return probe->wide_value;
    };
    PlacementRules::MapCellsQuery map_query_state{};
    map_query_state.context = &map_probe;
    map_query_state.flag = 0;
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
                                const PlacementRules&) noexcept -> std::int32_t {
        auto* probe = static_cast<PlacementRuleProbe*>(query.context);
        ++probe->narrow_calls;
        return probe->narrow_result;
    };
    rules.placement_wide = [](const PlacementRules::PlacementQuery& query,
                              const PlacementRules&) noexcept -> std::int32_t {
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

    PlacementRules invalid;
    invalid.test_map_cells = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = PlacementRules{};
    invalid.map_cells_narrow = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = PlacementRules{};
    invalid.map_cells_wide = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = PlacementRules{};
    invalid.test_placement = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = PlacementRules{};
    invalid.cells_blocked = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = PlacementRules{};
    invalid.placement_narrow = nullptr;
    CHECK_FALSE(invalid.valid());
    invalid = PlacementRules{};
    invalid.placement_wide = nullptr;
    CHECK_FALSE(invalid.valid());
}

TEST_CASE("PlacementRules map cells preserve narrow and wide reads, masks and boundaries") {
    PlacementRules rules;
    MapScript script;

    auto narrow = [&](std::int32_t x, std::int32_t y, int wanted, std::uint8_t mask, std::vector<int> results) {
        script = {};
        script.results = std::move(results);
        auto query = map_query(script);
        query.pos_x = x;
        query.pos_y = y;
        query.flag = 0;
        query.wanted_code = wanted;
        query.mask_cells = mask;
        return rules.test_map_cells(query, rules);
    };
    auto wide = [&](std::int32_t x, std::int32_t y, int wanted, std::uint8_t mask, std::vector<int> results) {
        script = {};
        script.results = std::move(results);
        auto query = map_query(script);
        query.pos_x = x;
        query.pos_y = y;
        query.flag = 1;
        query.wanted_code = wanted;
        query.mask_cells = mask;
        return rules.test_map_cells(query, rules);
    };

    CHECK(narrow(0x00028000, 0x00038000, 0x12, 0, {0x12, 0x12, 0x10, 0x12}) == 0);
    CHECK(script.calls == std::vector<std::pair<int, int>>{{2, 3}, {3, 3}, {2, 4}, {3, 4}});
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
    CHECK(script.calls == std::vector<std::pair<int, int>>{{-1, 3}, {0, 3}, {-1, 4}, {0, 4}});
    CHECK(narrow(0x7FFF0000, 0x00030000, 0x12, 0, {0x12, 0, 0, 0}) == 1);
    CHECK(script.calls == std::vector<std::pair<int, int>>{{32767, 3}, {32768, 3}, {32767, 4}, {32768, 4}});

    CHECK(wide(0x00020001, 0x00030001, 0x12, 0, {0x12, 0x12, 0x12, 0x12}) == 1);
    CHECK(script.calls == std::vector<std::pair<int, int>>{{2, 3}, {3, 3}, {2, 4}, {3, 4}});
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
    CHECK(script.calls == std::vector<std::pair<int, int>>{{2, 3}, {3, 3}, {2, 4}, {3, 4}, {1, 3}, {1, 4}});
    CHECK(wide(0x00020000, 0x00030001, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x13, 0x12}) == 0);
    CHECK(wide(0x00020000, 0x00030001, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x12, 0x13}) == 0);

    CHECK(wide(0x00020001, 0x00030000, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x12, 0x12}) == 1);
    CHECK(script.calls == std::vector<std::pair<int, int>>{{2, 3}, {3, 3}, {2, 4}, {3, 4}, {2, 2}, {3, 2}});
    CHECK(wide(0x00020001, 0x00030000, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x13, 0x12}) == 0);
    CHECK(wide(0x00020001, 0x00030000, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x12, 0x13}) == 0);

    CHECK(wide(0x00020000, 0x00030000, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12}) == 1);
    CHECK(script.calls ==
          std::vector<std::pair<int, int>>{{2, 3}, {3, 3}, {2, 4}, {3, 4}, {1, 3}, {1, 4}, {2, 2}, {3, 2}, {1, 2}});
    CHECK(wide(0x00020000, 0x00030000, 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x13}) == 0);
    CHECK(wide(0x00020000, 0x00030000, 0x10, 1, {0x1E, 0x1F, 0x1E, 0x1F, 0x1E, 0x1F, 0x1E, 0x1F, 0x1F}) == 1);
    CHECK(wide(0x00020000, 0x00030000, 0x10, 1, {0x1E, 0x1F, 0x1E, 0x1F, 0x1E, 0x1F, 0x1E, 0x1F, 0x2F}) == 0);

    CHECK(wide(0x7FFF0000, bits(0x80000000u), 0x12, 0, {0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12}) == 1);
    CHECK(script.calls.size() == 9);
    CHECK(script.calls[0] == std::pair<int, int>{32767, -32768});
    CHECK(script.calls[1] == std::pair<int, int>{32768, -32768});
    CHECK(script.calls[2] == std::pair<int, int>{32767, -32767});
    CHECK(script.calls[3] == std::pair<int, int>{32768, -32767});
    CHECK(script.calls[4] == std::pair<int, int>{32766, -32768});
    CHECK(script.calls[6] == std::pair<int, int>{32767, -32769});
    CHECK(script.calls[8] == std::pair<int, int>{32766, -32769});
}

TEST_CASE("PlacementRules cells blocked probes codes in order and honors field flag branches") {
    PlacementRules rules;

    auto run = [&](PlacementScript& script, std::int32_t probe_flag) {
        auto query = placement_query(script);
        query.pos_x = 0x00028001;
        query.pos_y = 0x00038001;
        query.probe_flag = probe_flag;
        return rules.cells_blocked(query, rules);
    };
    auto check_probe_calls = [](const PlacementScript& script, const std::vector<int>& wanted,
                                const std::vector<int>& masks, int field_reads) {
        REQUIRE(script.cell_test_calls.size() == wanted.size());
        for (std::size_t i = 0; i < wanted.size(); ++i) {
            CHECK(script.cell_test_calls[i][0] == wanted[i]);
            CHECK(script.cell_test_calls[i][1] == masks[i]);
        }
        CHECK(script.field_reads == field_reads);
        for (const auto& call : script.cell_test_calls) {
            CHECK(call[2] == 0x00028001);
            CHECK(call[3] == 0x00038001);
            CHECK(call[4] == 7);
        }
    };

    PlacementScript script;
    script.field_flag = 0;
    CHECK_FALSE(run(script, 7));
    check_probe_calls(script, {0x30, 0x40, 0x50, 0x80, 0x90, 0xE0, 0xF0, 0x10, 0x11, 0x20, 0xC0, 0xA2},
                      {1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0}, 1);

    script = {};
    script.field_flag = 1;
    CHECK_FALSE(run(script, 7));
    check_probe_calls(script, {0x30, 0x40, 0x50, 0x80, 0x90, 0xE0, 0xF0, 0x10, 0x20, 0xC0, 0xA2},
                      {1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0}, 1);

    script = {};
    script.cell_test_results = {0};
    CHECK(run(script, 7));
    CHECK(script.cell_test_calls.size() == 1);
    CHECK(script.field_reads == 0);

    script = {};
    script.cell_test_results = {1, 1, 1, 1, 1, 1, 1, 0};
    CHECK(run(script, 7));
    CHECK(script.cell_test_calls.size() == 8);
    CHECK(script.field_reads == 0);

    script = {};
    script.cell_test_results = {1, 1, 1, 1, 1, 1, 1, 1, 0};
    CHECK(run(script, 7));
    CHECK(script.cell_test_calls.size() == 9);
    CHECK(script.field_reads == 1);

    script = {};
    script.cell_test_results = {1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1};
    CHECK_FALSE(run(script, 7));
    check_probe_calls(script, {0x30, 0x40, 0x50, 0x80, 0x90, 0xE0, 0xF0, 0x10, 0x11, 0x20, 0x21, 0xC0, 0xA2},
                      {1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0}, 1);

    script = {};
    script.cell_test_results = {1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0};
    CHECK(run(script, 7));
    CHECK(script.cell_test_calls.size() == 11);

    script = {};
    script.cell_test_results = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0};
    CHECK(run(script, 7));
    check_probe_calls(script, {0x30, 0x40, 0x50, 0x80, 0x90, 0xE0, 0xF0, 0x10, 0x11, 0x20, 0xC0, 0xA0},
                      {1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1}, 1);

    script = {};
    script.cell_test_results = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0};
    CHECK(run(script, 7));
    check_probe_calls(script, {0x30, 0x40, 0x50, 0x80, 0x90, 0xE0, 0xF0, 0x10, 0x11, 0x20, 0xC0, 0xA0, 0xA2},
                      {1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 0}, 1);

    script = {};
    script.cell_test_results = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1};
    CHECK_FALSE(run(script, 7));
    CHECK(script.cell_test_calls.size() == 13);

    // The low byte of each result decides clear, matching the pinned mask.
    script = {};
    script.cell_test_results = {0x100};
    CHECK(run(script, 7));
    CHECK(script.cell_test_calls.size() == 1);
    script = {};
    script.cell_test_results = {0x101, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    CHECK_FALSE(run(script, 7));
    CHECK(script.cell_test_calls.size() == 12);
}

TEST_CASE("PlacementRules narrow placement preserves half probes, height wrap and actor height swap") {
    PlacementRules rules;
    use_scripted_blocked(rules);
    PlacementScript script;
    auto query = placement_query(script);
    query.probe_flag = 0x100;
    query.probe_range = -5;
    query.pos_y = 0x00030000;

    script.blocked_result = true;
    query.pos_x = 0x00020001;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.events == "b");
    CHECK(script.blocked_flags == std::vector<int>{0});
    CHECK(script.step_calls.empty());
    CHECK(script.height_reads == 0);

    script = {};
    query = placement_query(script);
    query.probe_flag = 0x100;
    query.probe_range = -5;
    query.pos_x = 0x00020001;
    query.pos_y = 0x00038001;
    script.height_result = 0;
    script.find_result = -1;
    script.actor_height_value = 123;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.events == "bssshaznz");
    CHECK(script.blocked_flags == std::vector<int>{0});
    CHECK(script.step_calls == std::vector<std::array<int, 3>>{{0x00020001, 0x00038001, 3},
                                                               {0x00020001, 0x00038001, 5},
                                                               {0x00020001, 0x00038001, 4}});
    CHECK(script.actor_height_sets == std::vector<int>{-5, 123});
    CHECK(script.find_observed_heights == std::vector<int>{-5});
    CHECK(script.find_modes == std::vector<int>{0});
    CHECK(script.actor_height_value == 123);

    script = {};
    query = placement_query(script);
    query.pos_x = 0x00020001;
    query.pos_y = 0x00030000;
    script.step_results = {{65, true}};
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.events == "bs");
    CHECK(script.height_reads == 0);

    script = {};
    query = placement_query(script);
    query.pos_x = 0x00020001;
    query.pos_y = 0x00030000;
    script.step_results = {{65, false}};
    CHECK(rules.test_placement(query, rules) == 0);
    script = {};
    query = placement_query(script);
    query.pos_x = 0x00020001;
    query.pos_y = 0x00030000;
    script.step_results = {{64, true}};
    CHECK(rules.test_placement(query, rules) == 0);
    script = {};
    query = placement_query(script);
    query.pos_x = 0x00020001;
    query.pos_y = 0x00030000;
    script.step_results = {{0x10041, true}};
    CHECK(rules.test_placement(query, rules) == 1);
    script = {};
    query = placement_query(script);
    query.pos_x = 0x00020001;
    query.pos_y = 0x00030000;
    script.step_results = {{-1, true}};
    CHECK(rules.test_placement(query, rules) == 0);

    // A y fraction probes down only; an aligned pair skips all step probes.
    script = {};
    query = placement_query(script);
    query.pos_x = 0x00020000;
    query.pos_y = 0x00030001;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.step_calls == std::vector<std::array<int, 3>>{{0x00020000, 0x00030001, 5}});
    CHECK(script.events == "bshaznz");

    script = {};
    query = placement_query(script);
    query.pos_x = 0x00020000;
    query.pos_y = 0x00030000;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.step_calls.empty());
    CHECK(script.events == "bhaznz");

    // Find results other than -1 count as occupied; actor height is restored either way.
    script = {};
    query = placement_query(script);
    query.pos_x = 0x00020000;
    query.pos_y = 0x00030000;
    query.probe_range = 92;
    script.height_result = 100;
    script.find_result = -1;
    script.actor_height_value = 321;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.events == "bhaznz");
    CHECK(script.actor_height_sets == std::vector<int>{92, 321});
    CHECK(script.find_modes == std::vector<int>{0});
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
    CHECK(script.find_modes == std::vector<int>{0});
    script = {};
    query = placement_query(script);
    query.pos_x = 0x00020000;
    query.pos_y = 0x00030000;
    query.probe_range = 193;
    script.height_result = 0;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.find_modes.empty());
    query.probe_range = 192;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.find_modes == std::vector<int>{0});
    script = {};
    query = placement_query(script);
    query.pos_x = 0x00020000;
    query.pos_y = 0x00030000;
    query.probe_range = std::numeric_limits<std::int32_t>::max();
    script.height_result = std::numeric_limits<std::int32_t>::min();
    CHECK(rules.test_placement(query, rules) == 1);
    query.probe_range = std::numeric_limits<std::int32_t>::min();
    script.height_result = std::numeric_limits<std::int32_t>::max();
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
    auto query = placement_query(script);
    query.probe_flag = 0x101;
    query.pos_x = 0x00020000;
    query.pos_y = 0x00030000;
    query.probe_range = 0;

    const std::array<std::array<int, 3>, 14> expected{{
        {0x00028000, 0x00038000, 4},
        {0x00028000, 0x00030000, 3},
        {0x00020000, 0x00038000, 5},
        {0x00018000, 0x00030000, 7},
        {0x00018000, 0x00040000, 7},
        {0x00028000, 0x00040000, 7},
        {0x00010000, 0x00038000, 1},
        {0x00030000, 0x00038000, 1},
        {0x00020000, 0x00028000, 1},
        {0x00030000, 0x00028000, 1},
        {0x00030000, 0x00038000, 1},
        {0x00028000, 0x00020000, 3},
        {0x00028000, 0x00040000, 3},
        {0x00018000, 0x00028000, 0},
    }};

    script.height_result = 0;
    script.find_result = -1;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.blocked_flags == std::vector<int>{1});
    CHECK(script.step_calls.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        CHECK(script.step_calls[i] == expected[i]);
    }
    CHECK(script.events == "b" + std::string(14, 's') + "haznz");
    CHECK(script.find_modes == std::vector<int>{1});

    for (std::size_t blocked_at = 0; blocked_at < expected.size(); ++blocked_at) {
        script = {};
        query = placement_query(script);
        query.probe_flag = 0x101;
        query.pos_x = 0x00020000;
        query.pos_y = 0x00030000;
        script.step_results.assign(expected.size(), PlacementRules::HeightStep{});
        script.step_results[blocked_at] = {65, true};
        CHECK(rules.test_placement(query, rules) == 1);
        CHECK(script.step_calls.size() == blocked_at + 1);
        CHECK(script.step_calls.back() == expected[blocked_at]);
        CHECK(script.height_reads == 0);
        CHECK(script.find_modes.empty());
    }

    // Non-blocking height wrap or inactive scratchpad continues.
    script = {};
    query = placement_query(script);
    query.probe_flag = 0x101;
    query.pos_x = 0x00020000;
    query.pos_y = 0x00030000;
    script.step_results.assign(expected.size(), PlacementRules::HeightStep{0x10041, false});
    script.find_result = 0;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.step_calls.size() == expected.size());
    script = {};
    query = placement_query(script);
    query.probe_flag = 0x101;
    query.pos_x = 0x00020000;
    query.pos_y = 0x00030000;
    script.step_results.assign(expected.size(), PlacementRules::HeightStep{64, true});
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.step_calls.size() == expected.size());

    // Fractional positions skip aligned boundary probes but still test placement range.
    script = {};
    query = placement_query(script);
    query.pos_x = 0x00028000;
    query.pos_y = 0x00038000;
    query.probe_flag = 1;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.step_calls.size() == 3);
    CHECK(script.events == "bssshaznz");
    CHECK(script.height_reads == 1);
    CHECK(script.find_modes == std::vector<int>{1});

    script = {};
    query = placement_query(script);
    query.pos_x = 0x00020000;
    query.pos_y = 0x00038000;
    query.probe_flag = 1;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.step_calls.size() == 8);
    CHECK(script.events == "b" + std::string(8, 's') + "haznz");
    CHECK(script.find_modes == std::vector<int>{1});
    for (std::size_t i = 0; i < 8; ++i) CHECK(script.step_calls[i] == expected[i]);

    script = {};
    query = placement_query(script);
    query.pos_x = 0x00028000;
    query.pos_y = 0x00030000;
    query.probe_flag = 1;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.step_calls.size() == 8);
    CHECK(script.events == "b" + std::string(8, 's') + "haznz");
    CHECK(script.find_modes == std::vector<int>{1});
    for (std::size_t i = 0; i < 3; ++i) CHECK(script.step_calls[i] == expected[i]);
    CHECK(script.step_calls[3] == std::array<int, 3>{0x00020000, 0x00028000, 1});
    CHECK(script.step_calls[7] == std::array<int, 3>{0x00028000, 0x00040000, 3});

    // Both aligned: the final corner probe, then the wide range test.
    script = {};
    query = placement_query(script);
    query.probe_flag = 0x101;
    query.pos_x = 0x00020000;
    query.pos_y = 0x00030000;
    query.probe_range = -92;
    script.height_result = 100;
    script.find_result = -1;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.step_calls.size() == expected.size());
    CHECK(script.find_modes == std::vector<int>{1});
    CHECK(script.actor_height_sets == std::vector<int>{-92, 100});
    script = {};
    query = placement_query(script);
    query.probe_flag = 0x101;
    query.pos_x = 0x00020000;
    query.pos_y = 0x00030000;
    query.probe_range = -293;
    script.height_result = -100;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.step_calls.size() == expected.size());
    CHECK(script.find_modes.empty());
    query.probe_range = -292;
    CHECK(rules.test_placement(query, rules) == 0);
    CHECK(script.find_modes == std::vector<int>{1});
    script = {};
    query = placement_query(script);
    query.probe_flag = 0x101;
    query.pos_x = 0x00020000;
    query.pos_y = 0x00030000;
    query.probe_range = 193;
    script.height_result = 0;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.find_modes.empty());
    query.probe_range = 192;
    script.find_result = 0;
    CHECK(rules.test_placement(query, rules) == 1);
    CHECK(script.find_modes == std::vector<int>{1});

    // Wrap around the 16-bit Coord integer boundaries.
    script = {};
    query = placement_query(script);
    query.probe_flag = 0x101;
    query.pos_x = 0x7FFF0000;
    query.pos_y = bits(0x80000000u);
    query.probe_range = 0;
    const std::array<std::array<int, 3>, 14> wrapped{{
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
    }};
    CHECK(rules.test_placement(query, rules) == 0);
    REQUIRE(script.step_calls.size() == wrapped.size());
    for (std::size_t i = 0; i < wrapped.size(); ++i) CHECK(script.step_calls[i] == wrapped[i]);
}

TEST_CASE("PlacementRules matches pinned game_placement_test comparison data") {
    PlacementRules rules;
    for (const auto& comparison : kComparison) {
        ComparisonModel model;
        model.flags = static_cast<std::uint32_t>(comparison.field_flag);
        auto map = map_query(model);
        map.pos_x = static_cast<std::int32_t>(comparison.x);
        map.pos_y = static_cast<std::int32_t>(comparison.y);
        map.flag = comparison.flag;
        map.wanted_code = comparison.wanted;
        map.mask_cells = comparison.mask;
        CHECK(rules.test_map_cells(map, rules) == comparison.map_result);

        model.actor_z = 100;
        auto placement = placement_query(model);
        placement.pos_x = static_cast<std::int32_t>(comparison.x);
        placement.pos_y = static_cast<std::int32_t>(comparison.y);
        placement.probe_flag = comparison.probe_flag;
        placement.probe_range = comparison.range;
        CHECK(rules.test_placement(placement, rules) == comparison.placement_result);
        CHECK(model.actor_z == 100);
    }
}

} // namespace
