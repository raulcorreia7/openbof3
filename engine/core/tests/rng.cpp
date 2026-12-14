#include <engine/core/rng.hpp>

#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace engine::core;
using namespace engine::core::literals;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

void test_xoshiro256pp() {
    Xoshiro256PlusPlus a{123456789ULL};
    Xoshiro256PlusPlus b{123456789ULL};
    for (int i = 0; i < 100; ++i) {
        check(a.next_u64() == b.next_u64(), "Xoshiro256PlusPlus determinism failed");
    }

    // Float range checks
    for (int i = 0; i < 100; ++i) {
        const f64 d = a.next_f64();
        const f32 f = a.next_f32();
        const u64 r = a.range(10, 20);
        check(d >= 0.0 && d < 1.0, "Xoshiro256PlusPlus next_f64 out of range");
        check(f >= 0.0f && f < 1.0f, "Xoshiro256PlusPlus next_f32 out of range");
        check(r >= 10 && r <= 20, "Xoshiro256PlusPlus range out of bounds");
    }

    // 2^128 jump produces deterministic, distinct substream
    Xoshiro256PlusPlus j1{42ULL};
    Xoshiro256PlusPlus j2{42ULL};
    Xoshiro256PlusPlus base{42ULL};
    j1.jump();
    j2.jump();
    check(j1.state() == j2.state(), "Xoshiro256PlusPlus jump not deterministic");
    check(j1.state() != base.state(), "Xoshiro256PlusPlus jump did not advance state");
    check(j1.next_u64() == j2.next_u64(), "Xoshiro256PlusPlus jumped sequence mismatch");
}

void test_pcg64_dxsm() {
    Pcg64Dxsm a{987654321ULL, 111ULL};
    Pcg64Dxsm b{987654321ULL, 111ULL};
    Pcg64Dxsm c{987654321ULL, 222ULL};

    bool any_diff_stream = false;
    for (int i = 0; i < 64; ++i) {
        const u64 va = a.next_u64();
        const u64 vb = b.next_u64();
        const u64 vc = c.next_u64();
        check(va == vb, "Pcg64Dxsm determinism failed");
        if (va != vc) any_diff_stream = true;
    }
    check(any_diff_stream, "Pcg64Dxsm different streams produced identical output");

    const auto saved = a.state();
    const u64 expected_next = a.next_u64();
    a.set_state(saved);
    check(a.next_u64() == expected_next, "Pcg64Dxsm state roundtrip failed");
}

void test_philox4x32_10() {
    Philox4x32_10 seq{0xDEADBEEFCAFEBABEULL};
    std::vector<Philox4x32_10::Block> blocks;
    blocks.reserve(16);
    for (int i = 0; i < 16; ++i) {
        blocks.push_back(seq.next_block());
    }

    // Counter seek must jump directly to the exact same block.
    Philox4x32_10 seeker{0xDEADBEEFCAFEBABEULL};
    seeker.seek(10);
    check(seeker.next_block() == blocks[10], "Philox4x32_10 seek(10) block mismatch");
    seeker.seek(0);
    check(seeker.next_block() == blocks[0], "Philox4x32_10 seek(0) block mismatch");

    // Stateless eval matches stateful next_block.
    const auto direct = Philox4x32_10::eval({7u, 0u, 0u, 0u}, seeker.key());
    check(direct == blocks[7], "Philox4x32_10 static eval mismatch");
}

void test_chacha8() {
    ChaCha8 a{0x123456789ABCDEF0ULL};
    ChaCha8 b{0x123456789ABCDEF0ULL};

    // Consume an odd number of 32-bit words (mid-block)
    for (int i = 0; i < 23; ++i) {
        check(a.next_u32() == b.next_u32(), "ChaCha8 determinism failed");
    }

    // Save mid-block state, advance, then restore and verify exact replay.
    const ChaCha8::State saved = a.save_state();
    std::array<u64, 32> expected{};
    for (u64& v : expected) v = a.next_u64();

    ChaCha8 restored{0ULL};
    restored.restore_state(saved);
    for (u64 v : expected) {
        check(restored.next_u64() == v, "ChaCha8 state roundtrip replay mismatch");
    }
}

void test_rng_hub_isolation() {
    RngHub hub1{77777ULL};
    RngHub hub2{77777ULL};

    // Advance fx_cosmetic heavily on hub1 only; battle & drops must remain 100% unaffected!
    for (int i = 0; i < 500; ++i) {
        (void)hub1.fx_cosmetic().next_u64();
    }

    for (int i = 0; i < 32; ++i) {
        check(hub1.battle().next_u64() == hub2.battle().next_u64(), "battle stream affected by fx_cosmetic");
        check(hub1.encounter().next_u64() == hub2.encounter().next_u64(), "encounter stream mismatch");
        check(hub1.drops().next_u64() == hub2.drops().next_u64(), "drops stream mismatch");
        check(hub1.ai().next_u64() == hub2.ai().next_u64(), "ai stream mismatch");
        check(hub1.minigame().next_u64() == hub2.minigame().next_u64(), "minigame stream mismatch");
    }

    // Distinct streams must not share identical sequences.
    RngHub hub3{77777ULL};
    check(hub3.battle().next_u64() != hub3.drops().next_u64(), "battle and drops streams collided");

    // Arbitrary custom StrId streams are deterministic and isolated.
    const u64 custom1 = hub1.stream("weather_table"_id).next_u64();
    const u64 custom2 = hub2.stream("weather_table"_id).next_u64();
    check(custom1 == custom2, "custom StrId stream not deterministic");

    // Reseed restores initial sequences.
    hub1.reseed(77777ULL);
    RngHub fresh{77777ULL};
    check(hub1.battle().next_u64() == fresh.battle().next_u64(), "RngHub reseed failed");
}

} // namespace

int main() {
    try {
        test_xoshiro256pp();
        test_pcg64_dxsm();
        test_philox4x32_10();
        test_chacha8();
        test_rng_hub_isolation();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
