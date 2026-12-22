#include <bof3/domain/sys/flag_bits.hpp>
#include <bof3/domain/sys/gte_math.hpp>
#include <bof3/domain/sys/setup_script.hpp>

#include <array>
#include <cstdint>
#include <cstring>
#include <doctest/doctest.h>
#include <vector>

namespace {

using bof3::i16;
using bof3::i32;
using bof3::u16;
using bof3::u32;
using bof3::u8;
using bof3::sys::Matrix;
using bof3::sys::PanelSortItem;
using bof3::sys::Pos2;

// Retail s_ScriptOpcodeLengths table from decomp src/engine/game/00/data.c.
constexpr std::array<u8, 16> kOpcodeLengths = {
    0x11, 0x10, 0x13, 0x12, 0x11, 0x12, 0x10, 0x11, 0x0C, 0x0D, 0x0E, 0x0E, 0x02, 0x04, 0x07, 0x00,
};

TEST_CASE("sys_primitives flag operations handle set, clear, test, toggle and index wrap") {
    std::array<u8, 32> bits{};

    CHECK(bof3::sys::set_flag_bit(bits.data(), 0u) == 0u);
    CHECK(bits[0] == 0x01u);
    CHECK(bof3::sys::test_flag_bit(bits.data(), 0) == 1);

    CHECK(bof3::sys::set_flag_bit(bits.data(), 255u) == 255u);
    CHECK(bits[31] == 0x80u);
    CHECK(bof3::sys::test_flag_bit(bits.data(), 255) == 1);
    CHECK(bof3::sys::test_flag_bit(bits.data(), -1) == 1);

    // Index >= 256 wraps modulo 256.
    CHECK(bof3::sys::set_flag_bit(bits.data(), 256u + 13u) == 13u);
    CHECK(bits[1] == static_cast<u8>(1u << 5u));
    CHECK(bof3::sys::test_flag_bit(bits.data(), 512 + 13) == 1);
    CHECK(bof3::sys::clear_flag_bit(bits.data(), 768u + 13u) == 13u);
    CHECK(bits[1] == 0u);
    CHECK(bof3::sys::test_flag_bit(bits.data(), 13) == 0);

    // Setting an already-set bit and clearing an already-clear bit are idempotent.
    CHECK(bof3::sys::set_flag_bit(bits.data(), 256u) == 0u);
    CHECK(bits[0] == 0x01u);
    CHECK(bof3::sys::clear_flag_bit(bits.data(), 5u) == 5u);
    CHECK(bits[0] == 0x01u);

    bof3::sys::toggle_flag_bit(bits.data(), 0u);
    CHECK(bof3::sys::test_flag_bit(bits.data(), 0) == 0);
    bof3::sys::toggle_flag_bit(bits.data(), 0u);
    CHECK(bof3::sys::test_flag_bit(bits.data(), 0) == 1);
    bof3::sys::toggle_flag_bit(bits.data(), 255u);
    CHECK(bof3::sys::test_flag_bit(bits.data(), 255) == 0);
}

TEST_CASE("sys_primitives copy_bytes_forward handles zero, non-overlapping and overlapping forward copy") {
    std::array<u8, 8> dst = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x11, 0x22};
    const std::array<u8, 4> src = {1, 2, 3, 4};

    // count == 0 is a no-op.
    bof3::sys::copy_bytes_forward(dst.data(), src.data(), 0);
    CHECK(dst[0] == 0xAA);
    CHECK(dst[1] == 0xBB);

    // Standard copy.
    bof3::sys::copy_bytes_forward(dst.data() + 2, src.data(), 4);
    CHECK(dst == std::array<u8, 8>{0xAA, 0xBB, 1, 2, 3, 4, 0x11, 0x22});

    // Overlapping forward copy (dest > src) propagates byte 0 across the range.
    std::array<u8, 6> fwd = {0x42, 0x01, 0x02, 0x03, 0x04, 0x99};
    bof3::sys::copy_bytes_forward(fwd.data() + 1, fwd.data(), 4);
    CHECK(fwd == std::array<u8, 6>{0x42, 0x42, 0x42, 0x42, 0x42, 0x99});

    // Overlapping backward copy (dest < src) shifts left.
    std::array<u8, 6> bwd = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60};
    bof3::sys::copy_bytes_forward(bwd.data(), bwd.data() + 2, 4);
    CHECK(bwd == std::array<u8, 6>{0x30, 0x40, 0x50, 0x60, 0x50, 0x60});
}

TEST_CASE("sys_primitives copy_string enforces limit byte wrap, stops at NUL and always terminates") {
    std::array<u8, 260> src{};
    for (bof3::usize i = 0; i < 258; ++i) {
        src[i] = static_cast<u8>('A' + (i % 26));
    }
    src[258] = 0u;

    std::array<u8, 260> dst{};
    dst.fill(0xCC);

    // limit == 0 writes only the terminator.
    bof3::sys::copy_string(dst.data(), src.data(), 0);
    CHECK(dst[0] == 0u);
    CHECK(dst[1] == 0xCCu);

    // limit == 256 wraps to 0.
    dst.fill(0xCC);
    bof3::sys::copy_string(dst.data(), src.data(), 256);
    CHECK(dst[0] == 0u);
    CHECK(dst[1] == 0xCCu);

    // limit == 259 wraps to 3.
    dst.fill(0xCC);
    bof3::sys::copy_string(dst.data(), src.data(), 259);
    CHECK(dst[0] == 'A');
    CHECK(dst[1] == 'B');
    CHECK(dst[2] == 'C');
    CHECK(dst[3] == 0u);
    CHECK(dst[4] == 0xCCu);

    // Stops early at source NUL.
    const std::array<u8, 6> short_src = {'h', 'i', 0u, 'x', 'y', 'z'};
    dst.fill(0xCC);
    bof3::sys::copy_string(dst.data(), short_src.data(), 10);
    CHECK(dst[0] == 'h');
    CHECK(dst[1] == 'i');
    CHECK(dst[2] == 0u);
    CHECK(dst[3] == 0xCCu);

    // Max wrapped length (255).
    dst.fill(0xCC);
    bof3::sys::copy_string(dst.data(), src.data(), 255);
    CHECK(std::memcmp(dst.data(), src.data(), 255) == 0);
    CHECK(dst[255] == 0u);
    CHECK(dst[256] == 0xCCu);
}

TEST_CASE("sys_primitives swap_panel_sort_items swaps full ABI structs") {
    u8 p0 = 1;
    u8 p1 = 2;
    u8 w0 = 3;
    u8 w1 = 4;
    PanelSortItem a{&p0, 0x1234u, 0x9234u, &w0};
    PanelSortItem b{&p1, 0x5678u, 0xD678u, &w1};

    bof3::sys::swap_panel_sort_items(a, b);
    CHECK(a.primitive == &p1);
    CHECK(a.z == 0x5678u);
    CHECK(a.tagged_z == 0xD678u);
    CHECK(a.work == &w1);
    CHECK(b.primitive == &p0);
    CHECK(b.z == 0x1234u);
    CHECK(b.tagged_z == 0x9234u);
    CHECK(b.work == &w0);

    // Self-swap is safe.
    bof3::sys::swap_panel_sort_items(a, a);
    CHECK(a.primitive == &p1);
    CHECK(a.z == 0x5678u);
    CHECK(a.tagged_z == 0xD678u);
    CHECK(a.work == &w1);
}

TEST_CASE("sys_primitives set_identity sets 3x3 diagonal to 4096 and preserves translation") {
    Matrix mat{};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            mat.m[r][c] = static_cast<i16>(100 + r * 10 + c);
        }
    }
    mat.t[0] = -123456;
    mat.t[1] = 654321;
    mat.t[2] = 42;

    bof3::sys::set_identity(mat);
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            CHECK(mat.m[r][c] == (r == c ? 4096 : 0));
        }
    }
    CHECK(mat.t[0] == -123456);
    CHECK(mat.t[1] == 654321);
    CHECK(mat.t[2] == 42);
}

TEST_CASE("sys_primitives triangle_winding truncates to signed 16-bit before sign-extending") {
    // Simple positive/negative cross products.
    CHECK(bof3::sys::triangle_winding(Pos2{0, 0}, Pos2{10, 0}, Pos2{10, 5}) == 50);
    CHECK(bof3::sys::triangle_winding(Pos2{0, 0}, Pos2{0, 10}, Pos2{5, 10}) == -50);
    CHECK(bof3::sys::triangle_winding(Pos2{1, 1}, Pos2{2, 2}, Pos2{3, 3}) == 0);

    // 16-bit wrap truncation: 200 * 200 = 40000 -> int16(-25536).
    CHECK(bof3::sys::triangle_winding(Pos2{0, 0}, Pos2{200, 0}, Pos2{200, 200}) == -25536);

    // Full 16-bit boundary: 0x8000 -> -32768.
    CHECK(bof3::sys::triangle_winding(Pos2{0, 0}, Pos2{256, 0}, Pos2{256, 128}) == -32768);

    // Extreme negative/positive coords (no UB in C++23).
    const i32 extreme = bof3::sys::triangle_winding(Pos2{-32768, -32768}, Pos2{32767, 0}, Pos2{0, 32767});
    const auto expected = static_cast<i32>(
        static_cast<i16>(static_cast<u16>((static_cast<u32>(32767 - (-32768)) * static_cast<u32>(32767 - 0)) -
                                          (static_cast<u32>(0 - (-32768)) * static_cast<u32>(0 - 32767)))));
    CHECK(extreme == expected);
}

TEST_CASE("sys_primitives count_command_glyphs matches Game_ReadCommand rules") {
    // Empty string.
    const std::array<u8, 1> empty = {0x00};
    CHECK(bof3::sys::count_command_glyphs(empty.data()) == 0);

    // Plain ASCII-like stream stopping at NUL.
    const std::array<u8, 5> plain = {0x41, 0x42, 0x43, 0x00, 0x44};
    CHECK(bof3::sys::count_command_glyphs(plain.data()) == 3);

    // Two-byte control codes (0x12, 0x13, 0x15) count as 1 glyph and consume 2 bytes.
    const std::array<u8, 9> controls = {0x12, 0x99, 0x13, 0x00, 0x15, 0x00, 0x41, 0x00, 0x42};
    CHECK(bof3::sys::count_command_glyphs(controls.data()) == 4);

    // Stops once 12 raw bytes have been consumed (even without NUL).
    const std::array<u8, 16> long_plain = {
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0,
    };
    CHECK(bof3::sys::count_command_glyphs(long_plain.data()) == 12);

    // A 2-byte control starting at raw offset 11 consumes bytes 11 and 12 (index=13 >= 12).
    const std::array<u8, 15> trailing_ctrl = {
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0x12, 0xAA, 0x41, 0,
    };
    CHECK(bof3::sys::count_command_glyphs(trailing_ctrl.data()) == 12);
}

TEST_CASE("sys_primitives setup script skip helpers traverse nested if blocks and chains") {
    // Build a stream with:
    //   0xF0 <p1> <p2>
    //     0xC0 <1 byte>         (len 0x02)
    //     0xF9 <id>             (len 2)
    //     0xFA                  (len 1)
    //     0xFD                  (else)
    //     0xF4 <p1>             (nested if-chain)
    //       0xC1 <1 byte>       (len 2)
    //       0xF8                (branch end)
    //       0xF6 <p2>           (else-if)
    //       0xC2 <1 byte>       (len 2)
    //       0xF7                (else)
    //       0xC3 <1 byte>       (len 2)
    //       0xF5                (chain end)
    //   0xFE                    (block end)
    //   0xAA                    (sentinel after block)
    std::vector<u8> stream = {
        0xF0, 0x01, 0x02, 0xC0, 0x11, 0xF9, 0x05, 0xFA, 0xFD, 0xF4, 0x03, 0xC1,
        0x22, 0xF8, 0xF6, 0x04, 0xC2, 0x33, 0xF7, 0xC3, 0x44, 0xF5, 0xFE, 0xAA,
    };

    u8* after_if = bof3::sys::skip_setup_branch(stream.data(), kOpcodeLengths);
    CHECK(after_if == stream.data() + stream.size() - 1);
    CHECK(*after_if == 0xAA);

    // Direct skip_setup_if_chain returns byte after 0xF5.
    u8* after_chain = bof3::sys::skip_setup_if_chain(stream.data() + 9, kOpcodeLengths);
    CHECK(after_chain == stream.data() + 22);
    CHECK(*after_chain == 0xFE);

    // skip_setup_chain_body consumes 0xF8 and returns the byte after it.
    u8* after_branch_end = bof3::sys::skip_setup_chain_body(stream.data() + 11, kOpcodeLengths);
    CHECK(after_branch_end == stream.data() + 14);
    CHECK(*after_branch_end == 0xF6);

    // skip_setup_chain_body stops at 0xF6 without consuming it.
    std::vector<u8> else_if_body = {
        0xC1, 0x22, // len 2
        0xF7,       // else (len 1)
        0xF6, 0x04, // else-if
        0xF8,       // branch end
    };
    u8* at_else_if = bof3::sys::skip_setup_chain_body(else_if_body.data(), kOpcodeLengths);
    CHECK(at_else_if == else_if_body.data() + 3);
    CHECK(*at_else_if == 0xF6);
}

TEST_CASE("sys_primitives run_setup_chain_body dispatches branch and record callbacks") {
    struct Trace {
        int branches = 0;
        int records = 0;
    };
    static Trace trace;
    trace = {};

    std::vector<u8> stream = {
        0x10, 0x00, // record
        0xF9, 0x07, // branch (len 2)
        0xF6, 0x02, // else-if (skipped by +2)
        0xF7,       // else (skipped by +1)
        0xF8,       // branch end (returns cursor + 1)
        0xBB,       // sentinel
    };

    auto run_branch = [](u8* p) -> u8* {
        ++trace.branches;
        return p + (*p == 0xF9 ? 2 : 1);
    };
    auto run_record = [](u8* p) -> u8* {
        ++trace.records;
        return p + 2;
    };

    u8* after = bof3::sys::run_setup_chain_body(stream.data(), run_branch, run_record);
    CHECK(trace.records == 1);
    CHECK(trace.branches == 1);
    CHECK(after == stream.data() + stream.size() - 1);
    CHECK(*after == 0xBB);
}

} // namespace
