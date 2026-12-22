#include <bof3/area_queries.hpp>

#include <array>
#include <cstddef>
#include <doctest/doctest.h>
#include <string_view>
#include <vector>

namespace {

using bof3::i16;
using bof3::i32;
using bof3::u16;
using bof3::u32;
using bof3::u8;

TEST_CASE("area_queries area_get_width decodes packed nibbles and enforces bounds") {
    std::array<u8, 8> arena{0xA3u, 0x71u, 0xF0u, 0x2Du, 0x00u, 0x00u, 0x00u, 0x00u};
    // width=4, height=2
    CHECK(bof3::area::area_get_width(0, 0, 4u, 2u, arena.data()) == 0xAu);
    CHECK(bof3::area::area_get_width(1, 0, 4u, 2u, arena.data()) == 0x3u);
    CHECK(bof3::area::area_get_width(2, 0, 4u, 2u, arena.data()) == 0x7u);
    CHECK(bof3::area::area_get_width(3, 0, 4u, 2u, arena.data()) == 0x1u);
    CHECK(bof3::area::area_get_width(0, 1, 4u, 2u, arena.data()) == 0xFu);
    CHECK(bof3::area::area_get_width(1, 1, 4u, 2u, arena.data()) == 0x0u);
    CHECK(bof3::area::area_get_width(2, 1, 4u, 2u, arena.data()) == 0x2u);
    CHECK(bof3::area::area_get_width(3, 1, 4u, 2u, arena.data()) == 0xDu);

    // Out-of-bounds checks (16-bit masked).
    CHECK(bof3::area::area_get_width(4, 0, 4u, 2u, arena.data()) == 0u);
    CHECK(bof3::area::area_get_width(0, 2, 4u, 2u, arena.data()) == 0u);
    CHECK(bof3::area::area_get_width(-1, 0, 4u, 2u, arena.data()) == 0u);
    CHECK(bof3::area::area_get_width(0, -1, 4u, 2u, arena.data()) == 0u);
    // Upper 16 bits ignored by mask.
    CHECK(bof3::area::area_get_width(0x10001, 0x20000, 4u, 2u, arena.data()) == 0x3u);
}

TEST_CASE("area_queries abs_delta and sign_of_delta preserve 16-bit wrap semantics") {
    CHECK(bof3::area::abs_delta(0) == 0);
    CHECK(bof3::area::abs_delta(42) == 42);
    CHECK(bof3::area::abs_delta(-42) == 42);
    CHECK(bof3::area::abs_delta(32767) == 32767);
    CHECK(bof3::area::abs_delta(-32767) == 32767);
    CHECK(bof3::area::abs_delta(-32768) == -32768);

    CHECK(bof3::area::sign_of_delta(0) == 0);
    CHECK(bof3::area::sign_of_delta(1) == 1);
    CHECK(bof3::area::sign_of_delta(-1) == -1);
    CHECK(bof3::area::sign_of_delta(0x10000) == 0);
    CHECK(bof3::area::sign_of_delta(0x17FFF) == 1);
    CHECK(bof3::area::sign_of_delta(0x18000) == -1);
}

TEST_CASE("area_queries is_footprint_on_screen checks all 4 corners and final height gap") {
    static std::vector<std::array<i32, 3>> projected;
    static i32 fail_corner = -1;
    static u16 final_y = 100u;

    auto sample = [](i32 x, i32 y) -> i16 { return static_cast<i16>(((x >> 14) + (y >> 14)) & 0xFF); };
    auto project = [](u16* out, i32 x, i32 y, i32 z) -> u16* {
        const i32 idx = static_cast<i32>(projected.size());
        projected.push_back({x, y, z});
        if (idx == fail_corner) {
            out[0] = 320u;
            out[1] = 10u;
        } else {
            out[0] = 160u;
            out[1] = (idx == 4) ? final_y : 120u;
        }
        return out;
    };

    projected.clear();
    fail_corner = -1;
    final_y = 100u;
    CHECK(bof3::area::is_footprint_on_screen(0, 0, 1, 92, sample, project));
    REQUIRE(projected.size() == 5u);
    const i32 step = 2 << 14;
    CHECK(projected[0][0] == step);
    CHECK(projected[0][1] == step);
    CHECK(projected[1][0] == step);
    CHECK(projected[1][1] == -step);
    CHECK(projected[2][0] == -step);
    CHECK(projected[2][1] == -step);
    CHECK(projected[3][0] == -step);
    CHECK(projected[3][1] == step);
    // 5th projection revisits corner 0.
    CHECK(projected[4][0] == step);
    CHECK(projected[4][1] == step);

    // Gap of 7 (< 8) fails.
    projected.clear();
    CHECK_FALSE(bof3::area::is_footprint_on_screen(0, 0, 1, 93, sample, project));
    CHECK(projected.size() == 5u);

    // Off-screen corner stops early.
    projected.clear();
    fail_corner = 2;
    CHECK_FALSE(bof3::area::is_footprint_on_screen(0, 0, 1, 0, sample, project));
    CHECK(projected.size() == 3u);
}

TEST_CASE("area_queries cell_set_code writes masked low byte at signed 16-bit coordinates") {
    std::array<u8, 64> cells{};
    bof3::area::cell_set_code(cells.data(), 8u, 3, 2, 0x1A5);
    CHECK(cells[2u * 8u + 3u] == 0xA5u);

    // Negative s16 column works relative to row base.
    bof3::area::cell_set_code(cells.data(), 8u, -1, 4, 0x7Eu);
    CHECK(cells[4u * 8u - 1u] == 0x7Eu);
}

TEST_CASE("area_queries run_setup_if_chain evaluates first matching branch and skips rest") {
    static i32 calls_test = 0;
    static std::vector<u8> ran;
    static std::vector<u8> skipped;

    auto test_eq_two = [](u8** cursor) -> bool {
        ++calls_test;
        const bool match = (**cursor == 2u);
        *cursor += 1;
        return match;
    };
    auto run_body = [](u8* script) -> u8* {
        ran.push_back(*script);
        return script + 1;
    };
    auto skip_body = [](u8* script) -> u8* {
        skipped.push_back(*script);
        return script + 1;
    };

    const std::array<bof3::area::SetupTestFn, 1> tests{test_eq_two};

    // Lead 0: ELSE_IF(arg=1, dummy, body=0x11), ELSE_IF(arg=2, dummy, body=0x22), ELSE(body=0x33), END
    std::array<u8, 12> stream{
        0x00u, 0xF6u, 1u, 0u, 0x11u, 0xF6u, 2u, 0u, 0x22u, 0xF7u, 0x33u, 0xF5u,
    };
    calls_test = 0;
    ran.clear();
    skipped.clear();
    u8* end = bof3::area::run_setup_if_chain(stream.data(), tests.data(), run_body, skip_body);
    CHECK(end == stream.data() + stream.size());
    CHECK(calls_test == 2);
    CHECK(ran == std::vector<u8>{0x22u});
    CHECK(skipped == std::vector<u8>{0x11u, 0x33u});

    // No ELSE_IF matches -> runs ELSE branch.
    std::array<u8, 8> else_stream{
        0x00u, 0xF6u, 9u, 0u, 0x44u, 0xF7u, 0x55u, 0xF5u,
    };
    calls_test = 0;
    ran.clear();
    skipped.clear();
    end = bof3::area::run_setup_if_chain(else_stream.data(), tests.data(), run_body, skip_body);
    CHECK(end == else_stream.data() + else_stream.size());
    CHECK(calls_test == 1);
    CHECK(ran == std::vector<u8>{0x55u});
    CHECK(skipped == std::vector<u8>{0x44u});
}

TEST_CASE("area_queries run_setup_record dispatches all 16 high nibbles and advances cursor") {
    static i32 last_id = -1;
    static u8* last_script = nullptr;

    const bof3::area::SetupRecordHandlers handlers{
        .spawn_from_record =
            [](u8* s) {
                last_id = 0;
                last_script = s;
            },
        .spawn_no_route =
            [](u8* s) {
                last_id = 1;
                last_script = s;
            },
        .spawn_attached =
            [](u8* s) {
                last_id = 2;
                last_script = s;
            },
        .spawn_voiced =
            [](u8* s) {
                last_id = 3;
                last_script = s;
            },
        .spawn_with_action =
            [](u8* s) {
                last_id = 4;
                last_script = s;
            },
        .spawn_attached_fixed_flags =
            [](u8* s) {
                last_id = 5;
                last_script = s;
            },
        .spawn_party_from_record =
            [](u8* s) {
                last_id = 6;
                last_script = s;
            },
        .spawn_battle_entry =
            [](u8* s) {
                last_id = 7;
                last_script = s;
            },
        .spawn_blocker =
            [](u8* s) {
                last_id = 8;
                last_script = s;
            },
        .spawn_search_spot =
            [](u8* s) {
                last_id = 9;
                last_script = s;
            },
        .spawn_from_def_row =
            [](u8* s) {
                last_id = 10;
                last_script = s;
            },
        .spawn_party_from_def_row =
            [](u8* s) {
                last_id = 11;
                last_script = s;
            },
        .scroll_init_route =
            [](u8* s) {
                last_id = 12;
                last_script = s;
            },
        .set_entity_callback =
            [](u8* s) {
                last_id = 13;
                last_script = s;
            },
        .create_actor =
            [](u8* s) {
                last_id = 14;
                last_script = s;
            },
    };

    const std::array<u8, 16> lengths{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    std::array<u8, 32> script{};
    for (u32 nib = 0u; nib < 16u; ++nib) {
        script[0] = static_cast<u8>((nib << 4u) | 0x05u);
        last_id = -1;
        last_script = nullptr;
        u8* next = bof3::area::run_setup_record(script.data(), lengths.data(), handlers);
        const i32 expected = (nib == 15u) ? 0 : static_cast<i32>(nib);
        CHECK(last_id == expected);
        CHECK(last_script == script.data());
        CHECK(next == script.data() + lengths[nib]);
    }
}

TEST_CASE("area_queries script_find_slot handles direct offset and mode-10 scan") {
    std::array<u8, bof3::area::kFieldActorCount * bof3::area::kActorStride> actors{};
    // Bit 0x80 clear -> (code & 0x3F) + 0x1E.
    CHECK(bof3::area::script_find_slot(0x00, actors.data()) == 0x1E);
    CHECK(bof3::area::script_find_slot(0x3F, actors.data()) == 0x5D);
    CHECK(bof3::area::script_find_slot(0x45, actors.data()) == 0x23);

    // Mark rows 2, 7, 15 with vars[3] == 10.
    actors[2u * bof3::area::kActorStride + bof3::area::kActorVars3Offset] = 10u;
    actors[7u * bof3::area::kActorStride + bof3::area::kActorVars3Offset] = 10u;
    actors[15u * bof3::area::kActorStride + bof3::area::kActorVars3Offset] = 10u;
    CHECK(bof3::area::script_find_slot(0x80, actors.data()) == 0);
    CHECK(bof3::area::script_find_slot(0x82, actors.data()) == 2);
    // Not enough mode-10 rows -> returns raw (code & 0x3F).
    CHECK(bof3::area::script_find_slot(0x85, actors.data()) == 5);
}

TEST_CASE("area_queries apply_camera_matrix calls MulMatrix2, SetRotMatrix, SetTransMatrix in order") {
    static std::vector<const char*> calls;
    static void* seen_m0 = nullptr;
    static void* seen_m1 = nullptr;
    static void* seen_rot = nullptr;
    static void* seen_trans = nullptr;

    calls.clear();
    u8 cam[64]{};
    u8 mat[32]{};
    bof3::area::apply_camera_matrix(
        cam + bof3::area::kAreaCameraMatrixOffset, mat,
        [](void* m0, void* m1) -> void* {
            calls.push_back("mul");
            seen_m0 = m0;
            seen_m1 = m1;
            return m1;
        },
        [](void* m) {
            calls.push_back("rot");
            seen_rot = m;
        },
        [](void* m) {
            calls.push_back("trans");
            seen_trans = m;
        });
    REQUIRE(calls.size() == 3u);
    CHECK(std::string_view(calls[0]) == "mul");
    CHECK(std::string_view(calls[1]) == "rot");
    CHECK(std::string_view(calls[2]) == "trans");
    CHECK(seen_m0 == cam + 0x10u);
    CHECK(seen_m1 == mat);
    CHECK(seen_rot == mat);
    CHECK(seen_trans == mat);
}

} // namespace
