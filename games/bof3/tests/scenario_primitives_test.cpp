#include <bof3/domain/scenario/flag_bits.hpp>
#include <bof3/domain/scenario/setup_script.hpp>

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

// Retail s_ScriptOpcodeLengths table from decomp src/engine/game/00/data.c.
constexpr std::array<u8, 16> kOpcodeLengths = {
    0x11, 0x10, 0x13, 0x12, 0x11, 0x12, 0x10, 0x11, 0x0C, 0x0D, 0x0E, 0x0E, 0x02, 0x04, 0x07, 0x00,
};

TEST_CASE("sys_primitives flag operations handle set, clear, test, toggle and index wrap") {
    std::array<u8, 32> bits{};

    CHECK(bof3::domain::scenario::SetFlagBit(bits.data(), 0u) == 0u);
    CHECK(bits[0] == 0x01u);
    CHECK(bof3::domain::scenario::TestFlagBit(bits.data(), 0) == 1);

    CHECK(bof3::domain::scenario::SetFlagBit(bits.data(), 255u) == 255u);
    CHECK(bits[31] == 0x80u);
    CHECK(bof3::domain::scenario::TestFlagBit(bits.data(), 255) == 1);
    CHECK(bof3::domain::scenario::TestFlagBit(bits.data(), -1) == 1);

    // Index >= 256 wraps modulo 256.
    CHECK(bof3::domain::scenario::SetFlagBit(bits.data(), 256u + 13u) == 13u);
    CHECK(bits[1] == static_cast<u8>(1u << 5u));
    CHECK(bof3::domain::scenario::TestFlagBit(bits.data(), 512 + 13) == 1);
    CHECK(bof3::domain::scenario::ClearFlagBit(bits.data(), 768u + 13u) == 13u);
    CHECK(bits[1] == 0u);
    CHECK(bof3::domain::scenario::TestFlagBit(bits.data(), 13) == 0);

    // Setting an already-set bit and clearing an already-clear bit are idempotent.
    CHECK(bof3::domain::scenario::SetFlagBit(bits.data(), 256u) == 0u);
    CHECK(bits[0] == 0x01u);
    CHECK(bof3::domain::scenario::ClearFlagBit(bits.data(), 5u) == 5u);
    CHECK(bits[0] == 0x01u);

    bof3::domain::scenario::ToggleFlagBit(bits.data(), 0u);
    CHECK(bof3::domain::scenario::TestFlagBit(bits.data(), 0) == 0);
    bof3::domain::scenario::ToggleFlagBit(bits.data(), 0u);
    CHECK(bof3::domain::scenario::TestFlagBit(bits.data(), 0) == 1);
    bof3::domain::scenario::ToggleFlagBit(bits.data(), 255u);
    CHECK(bof3::domain::scenario::TestFlagBit(bits.data(), 255) == 0);
}

TEST_CASE("sys_primitives copy_bytes_forward handles zero, non-overlapping and overlapping forward copy") {
    std::array<u8, 8> dst = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x11, 0x22};
    const std::array<u8, 4> src = {1, 2, 3, 4};

    // count == 0 is a no-op.
    bof3::domain::scenario::CopyBytesForward(dst.data(), src.data(), 0);
    CHECK(dst[0] == 0xAA);
    CHECK(dst[1] == 0xBB);

    // Standard copy.
    bof3::domain::scenario::CopyBytesForward(dst.data() + 2, src.data(), 4);
    CHECK(dst == std::array<u8, 8>{0xAA, 0xBB, 1, 2, 3, 4, 0x11, 0x22});

    // Overlapping forward copy (dest > src) propagates byte 0 across the range.
    std::array<u8, 6> fwd = {0x42, 0x01, 0x02, 0x03, 0x04, 0x99};
    bof3::domain::scenario::CopyBytesForward(fwd.data() + 1, fwd.data(), 4);
    CHECK(fwd == std::array<u8, 6>{0x42, 0x42, 0x42, 0x42, 0x42, 0x99});

    // Overlapping backward copy (dest < src) shifts left.
    std::array<u8, 6> bwd = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60};
    bof3::domain::scenario::CopyBytesForward(bwd.data(), bwd.data() + 2, 4);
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
    bof3::domain::scenario::CopyString(dst.data(), src.data(), 0);
    CHECK(dst[0] == 0u);
    CHECK(dst[1] == 0xCCu);

    // limit == 256 wraps to 0.
    dst.fill(0xCC);
    bof3::domain::scenario::CopyString(dst.data(), src.data(), 256);
    CHECK(dst[0] == 0u);
    CHECK(dst[1] == 0xCCu);

    // limit == 259 wraps to 3.
    dst.fill(0xCC);
    bof3::domain::scenario::CopyString(dst.data(), src.data(), 259);
    CHECK(dst[0] == 'A');
    CHECK(dst[1] == 'B');
    CHECK(dst[2] == 'C');
    CHECK(dst[3] == 0u);
    CHECK(dst[4] == 0xCCu);

    // Stops early at source NUL.
    const std::array<u8, 6> short_src = {'h', 'i', 0u, 'x', 'y', 'z'};
    dst.fill(0xCC);
    bof3::domain::scenario::CopyString(dst.data(), short_src.data(), 10);
    CHECK(dst[0] == 'h');
    CHECK(dst[1] == 'i');
    CHECK(dst[2] == 0u);
    CHECK(dst[3] == 0xCCu);

    // Max wrapped length (255).
    dst.fill(0xCC);
    bof3::domain::scenario::CopyString(dst.data(), src.data(), 255);
    CHECK(std::memcmp(dst.data(), src.data(), 255) == 0);
    CHECK(dst[255] == 0u);
    CHECK(dst[256] == 0xCCu);
}

TEST_CASE("sys_primitives count_command_glyphs matches Game_ReadCommand rules") {
    // Empty string.
    const std::array<u8, 1> empty = {0x00};
    CHECK(bof3::domain::scenario::CountCommandGlyphs(empty.data()) == 0);

    // Plain ASCII-like stream stopping at NUL.
    const std::array<u8, 5> plain = {0x41, 0x42, 0x43, 0x00, 0x44};
    CHECK(bof3::domain::scenario::CountCommandGlyphs(plain.data()) == 3);

    // Two-byte control codes (0x12, 0x13, 0x15) count as 1 glyph and consume 2 bytes.
    const std::array<u8, 9> controls = {0x12, 0x99, 0x13, 0x00, 0x15, 0x00, 0x41, 0x00, 0x42};
    CHECK(bof3::domain::scenario::CountCommandGlyphs(controls.data()) == 4);

    // Stops once 12 raw bytes have been consumed (even without NUL).
    const std::array<u8, 16> long_plain = {
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0,
    };
    CHECK(bof3::domain::scenario::CountCommandGlyphs(long_plain.data()) == 12);

    // A 2-byte control starting at raw offset 11 consumes bytes 11 and 12 (index=13 >= 12).
    const std::array<u8, 15> trailing_ctrl = {
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0x12, 0xAA, 0x41, 0,
    };
    CHECK(bof3::domain::scenario::CountCommandGlyphs(trailing_ctrl.data()) == 12);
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

    u8* after_if = bof3::domain::scenario::SkipSetupBranch(stream.data(), kOpcodeLengths);
    CHECK(after_if == stream.data() + stream.size() - 1);
    CHECK(*after_if == 0xAA);

    // Direct skip_setup_if_chain returns byte after 0xF5.
    u8* after_chain = bof3::domain::scenario::SkipSetupIfChain(stream.data() + 9, kOpcodeLengths);
    CHECK(after_chain == stream.data() + 22);
    CHECK(*after_chain == 0xFE);

    // skip_setup_chain_body consumes 0xF8 and returns the byte after it.
    u8* after_branch_end = bof3::domain::scenario::SkipSetupChainBody(stream.data() + 11, kOpcodeLengths);
    CHECK(after_branch_end == stream.data() + 14);
    CHECK(*after_branch_end == 0xF6);

    // skip_setup_chain_body stops at 0xF6 without consuming it.
    std::vector<u8> else_if_body = {
        0xC1, 0x22, // len 2
        0xF7,       // else (len 1)
        0xF6, 0x04, // else-if
        0xF8,       // branch end
    };
    u8* at_else_if = bof3::domain::scenario::SkipSetupChainBody(else_if_body.data(), kOpcodeLengths);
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

    u8* after = bof3::domain::scenario::RunSetupChainBody(stream.data(), run_branch, run_record);
    CHECK(trace.records == 1);
    CHECK(trace.branches == 1);
    CHECK(after == stream.data() + stream.size() - 1);
    CHECK(*after == 0xBB);
}

} // namespace
