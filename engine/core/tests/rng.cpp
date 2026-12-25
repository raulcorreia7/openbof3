#include <engine/core/random/rng.hpp>

#include <array>
#include <bit>
#include <cmath>
#include <doctest/doctest.h>
#include <limits>
#include <vector>

namespace {

using namespace core;
using namespace core::literals;

[[nodiscard]] f64 PearsonCorrelation(const std::vector<f64>& xs, const std::vector<f64>& ys) {
    const usize n = xs.size();
    f64 mean_x = 0.0;
    f64 mean_y = 0.0;
    for (usize i = 0; i < n; ++i) {
        mean_x += xs[i];
        mean_y += ys[i];
    }
    mean_x /= static_cast<f64>(n);
    mean_y /= static_cast<f64>(n);

    f64 cov = 0.0;
    f64 var_x = 0.0;
    f64 var_y = 0.0;
    for (usize i = 0; i < n; ++i) {
        const f64 dx = xs[i] - mean_x;
        const f64 dy = ys[i] - mean_y;
        cov += dx * dy;
        var_x += dx * dx;
        var_y += dy * dy;
    }
    return cov / std::sqrt(var_x * var_y);
}

TEST_CASE("rng: test_xoshiro256pp") {
    Xoshiro256PlusPlus a{123456789ULL};
    Xoshiro256PlusPlus b{123456789ULL};
    for (int i = 0; i < 100; ++i) {
        REQUIRE_MESSAGE(a.NextU64() == b.NextU64(), "Xoshiro256PlusPlus determinism failed");
    }

    // Float and integer range checks
    for (int i = 0; i < 100; ++i) {
        const f64 d = a.NextF64();
        const f32 f = a.NextF32();
        const u64 r = a.Range(10, 20);
        REQUIRE_MESSAGE((d >= 0.0 && d < 1.0), "Xoshiro256PlusPlus next_f64 out of range");
        REQUIRE_MESSAGE((f >= 0.0f && f < 1.0f), "Xoshiro256PlusPlus next_f32 out of range");
        REQUIRE_MESSAGE((r >= 10 && r <= 20), "Xoshiro256PlusPlus range out of bounds");
    }

    // Degenerate and full-width range edge cases
    CHECK(a.Range(7u, 7u) == 7u);
    CHECK(a.Range(12u, 4u) == 12u);
    (void)a.Range(0u, std::numeric_limits<u64>::max());

    // All-zero state is normalized to non-zero in ctor and set_state()
    Xoshiro256PlusPlus from_zero_state{Xoshiro256PlusPlus::State{0, 0, 0, 0}};
    CHECK(from_zero_state.GetState() != Xoshiro256PlusPlus::State{0, 0, 0, 0});
    CHECK(from_zero_state.NextU64() != 0u);

    from_zero_state.SetState(Xoshiro256PlusPlus::State{0, 0, 0, 0});
    CHECK(from_zero_state.GetState() != Xoshiro256PlusPlus::State{0, 0, 0, 0});
    CHECK(from_zero_state.NextU64() != 0u);
}

TEST_CASE("rng: test_xoshiro256pp_state_serialization") {
    Xoshiro256PlusPlus orig{0xCAFEBABE12345678ULL};
    for (int i = 0; i < 17; ++i) {
        (void)orig.NextU64();
    }

    const Xoshiro256PlusPlus::State raw_state = orig.GetState();
    const Xoshiro256PlusPlus::SerializedState wire = orig.SerializeState();
    static_assert(Xoshiro256PlusPlus::kStateBytes == 32u);
    CHECK(wire.size() == 32u);

    // Verify canonical little-endian byte order for lane 0
    for (usize b = 0; b < 8; ++b) {
        CHECK(static_cast<u8>(wire[b]) == static_cast<u8>((raw_state[0] >> (b * 8u)) & 0xFFu));
    }

    std::array<u64, 64> expected{};
    for (u64& v : expected) v = orig.NextU64();

    // Roundtrip via from_bytes()
    const Opt<Xoshiro256PlusPlus> restored_opt = Xoshiro256PlusPlus::FromBytes(ByteSpan{wire});
    REQUIRE(restored_opt.has_value());
    Xoshiro256PlusPlus restored = *restored_opt;
    CHECK(restored.GetState() == raw_state);
    for (u64 v : expected) {
        REQUIRE(restored.NextU64() == v);
    }

    // Roundtrip via deserialize_state()
    Xoshiro256PlusPlus target{999ULL};
    REQUIRE(target.DeserializeState(ByteSpan{wire}));
    for (u64 v : expected) {
        REQUIRE(target.NextU64() == v);
    }

    // Reject wrong sizes and all-zero payloads without mutating existing state
    const Xoshiro256PlusPlus::State preserved = target.GetState();
    CHECK_FALSE(target.DeserializeState(ByteSpan{}));
    CHECK_FALSE(target.DeserializeState(ByteSpan{wire.data(), 16u}));
    CHECK_FALSE(target.DeserializeState(ByteSpan{wire.data(), 31u}));
    std::array<byte, 33> too_long{};
    CHECK_FALSE(target.DeserializeState(ByteSpan{too_long}));
    std::array<byte, 32> all_zero{};
    CHECK_FALSE(target.DeserializeState(ByteSpan{all_zero}));
    CHECK_FALSE(Xoshiro256PlusPlus::FromBytes(ByteSpan{all_zero}).has_value());
    CHECK(target.GetState() == preserved);
}

TEST_CASE("rng: test_splitmix64_seed_decorrelation") {
    // Adjacent seeds 0..255 must yield distinct 256-bit states and distinct initial outputs
    std::vector<Xoshiro256PlusPlus::State> states;
    std::vector<u64> first_outputs;
    states.reserve(256);
    first_outputs.reserve(256);
    for (u64 seed = 0; seed < 256; ++seed) {
        Xoshiro256PlusPlus rng{seed};
        states.push_back(rng.GetState());
        first_outputs.push_back(rng.NextU64());
    }
    for (usize i = 0; i < states.size(); ++i) {
        for (usize j = i + 1; j < states.size(); ++j) {
            REQUIRE_MESSAGE(states[i] != states[j], "SplitMix64 adjacent seeds collided in state");
            REQUIRE_MESSAGE(first_outputs[i] != first_outputs[j], "SplitMix64 adjacent seeds collided in output");
        }
    }

    // Single-bit seed flips must avalanche ~50% of all 256 state bits and ~50% of 64 output bits
    constexpr u64 kBaseSeed = 0x0123456789ABCDEFULL;
    Xoshiro256PlusPlus base_rng{kBaseSeed};
    const Xoshiro256PlusPlus::State base_state = base_rng.GetState();
    const u64 base_out = base_rng.NextU64();

    usize total_state_hamming = 0;
    usize total_out_hamming = 0;
    for (u32 bit = 0; bit < 64u; ++bit) {
        Xoshiro256PlusPlus flipped{kBaseSeed ^ (u64{1} << bit)};
        const Xoshiro256PlusPlus::State st = flipped.GetState();
        const u64 out = flipped.NextU64();

        usize state_diff = 0;
        for (usize lane = 0; lane < 4; ++lane) {
            state_diff += static_cast<usize>(std::popcount(base_state[lane] ^ st[lane]));
        }
        CHECK(state_diff >= 64u);
        total_state_hamming += state_diff;
        total_out_hamming += static_cast<usize>(std::popcount(base_out ^ out));
    }

    const f64 mean_state_hamming = static_cast<f64>(total_state_hamming) / 64.0;
    const f64 mean_out_hamming = static_cast<f64>(total_out_hamming) / 64.0;
    CHECK(mean_state_hamming > 108.0);
    CHECK(mean_state_hamming < 148.0);
    CHECK(mean_out_hamming > 26.0);
    CHECK(mean_out_hamming < 38.0);
}

TEST_CASE("rng: test_xoshiro256pp_jump_and_split_stream_independence") {
    // 1. Determinism and exact F2-linear commutation: jump(step^k(s)) == step^k(jump(s))
    Xoshiro256PlusPlus a{42ULL};
    Xoshiro256PlusPlus b{42ULL};
    a.Jump();
    for (int i = 0; i < 37; ++i) {
        (void)a.NextU64();
        (void)b.NextU64();
    }
    b.Jump();
    REQUIRE_MESSAGE(a.GetState() == b.GetState(), "jump() failed F2-linear commutation with next_u64()");

    Xoshiro256PlusPlus la{42ULL};
    Xoshiro256PlusPlus lb{42ULL};
    la.LongJump();
    for (int i = 0; i < 37; ++i) {
        (void)la.NextU64();
        (void)lb.NextU64();
    }
    lb.LongJump();
    REQUIRE_MESSAGE(la.GetState() == lb.GetState(), "long_jump() failed F2-linear commutation with next_u64()");

    // 2. split_stream(domain_id) is pure (does not mutate parent), deterministic, and domain-separated
    const Xoshiro256PlusPlus parent{0x51A7'2026ULL};
    const Xoshiro256PlusPlus::State parent_before = parent.GetState();
    Xoshiro256PlusPlus s_dom0_a = parent.SplitStream(u64{0});
    Xoshiro256PlusPlus s_dom0_b = parent.SplitStream(u64{0});
    Xoshiro256PlusPlus s_dom1 = parent.SplitStream(u64{1});
    Xoshiro256PlusPlus s_dom2 = parent.SplitStream(u64{2});
    Xoshiro256PlusPlus s_named = parent.SplitStream("loot_table"_id);
    CHECK(parent.GetState() == parent_before);
    CHECK(s_dom0_a.GetState() == s_dom0_b.GetState());
    CHECK(s_dom0_a.GetState() != parent.GetState());
    CHECK(s_dom0_a.GetState() != s_dom1.GetState());
    CHECK(s_dom1.GetState() != s_dom2.GetState());
    CHECK(s_dom0_a.GetState() != s_named.GetState());

    // 3. Statistical independence across base, jump(), 2*jump(), long_jump(), and split_stream()
    Xoshiro256PlusPlus base{0x51A7'2026ULL};
    Xoshiro256PlusPlus j1{0x51A7'2026ULL};
    j1.Jump();
    Xoshiro256PlusPlus j2 = j1;
    j2.Jump();
    Xoshiro256PlusPlus lj{0x51A7'2026ULL};
    lj.LongJump();

    std::array<Xoshiro256PlusPlus*, 7> streams = {&base, &j1, &j2, &lj, &s_dom0_a, &s_dom1, &s_named};
    constexpr usize kSamples = 1024;
    std::array<std::vector<u64>, 7> u64_seqs;
    std::array<std::vector<f64>, 7> f64_seqs;
    for (usize s = 0; s < streams.size(); ++s) {
        u64_seqs[s].reserve(kSamples);
        f64_seqs[s].reserve(kSamples);
        for (usize i = 0; i < kSamples; ++i) {
            const u64 v = streams[s]->NextU64();
            u64_seqs[s].push_back(v);
            f64_seqs[s].push_back(static_cast<f64>(v >> 11u) * (1.0 / 9007199254740992.0));
        }
    }

    for (usize i = 0; i < streams.size(); ++i) {
        for (usize j = i + 1; j < streams.size(); ++j) {
            usize collisions = 0;
            usize hamming_sum = 0;
            for (usize k = 0; k < kSamples; ++k) {
                if (u64_seqs[i][k] == u64_seqs[j][k]) ++collisions;
                hamming_sum += static_cast<usize>(std::popcount(u64_seqs[i][k] ^ u64_seqs[j][k]));
            }
            CHECK(collisions == 0u);
            const f64 mean_hamming = static_cast<f64>(hamming_sum) / static_cast<f64>(kSamples);
            CHECK(mean_hamming > 29.0);
            CHECK(mean_hamming < 35.0);
            const f64 corr = PearsonCorrelation(f64_seqs[i], f64_seqs[j]);
            CHECK(std::abs(corr) < 0.12);
        }
    }
}

TEST_CASE("rng: test_xoshiro256pp_uniformity") {
    Xoshiro256PlusPlus rng{0x5EED'1234'5678'9ABCULL};

    // 1. Per-bit balance across all 64 output bits
    constexpr usize kBitSamples = 65536;
    std::array<usize, 64> bit_ones{};
    for (usize i = 0; i < kBitSamples; ++i) {
        const u64 v = rng.NextU64();
        for (u32 b = 0; b < 64u; ++b) {
            bit_ones[b] += static_cast<usize>((v >> b) & 1ULL);
        }
    }
    for (u32 b = 0; b < 64u; ++b) {
        const f64 ratio = static_cast<f64>(bit_ones[b]) / static_cast<f64>(kBitSamples);
        CHECK(ratio > 0.48);
        CHECK(ratio < 0.52);
    }

    // 2. Chi-squared uniformity for next_f64() over 16 equal buckets
    constexpr usize kFloatSamples = 65536;
    constexpr usize kBuckets = 16;
    std::array<usize, kBuckets> f64_bins{};
    f64 sum_f64 = 0.0;
    for (usize i = 0; i < kFloatSamples; ++i) {
        const f64 x = rng.NextF64();
        REQUIRE((x >= 0.0 && x < 1.0));
        sum_f64 += x;
        const auto bin = static_cast<usize>(x * static_cast<f64>(kBuckets));
        ++f64_bins[bin < kBuckets ? bin : (kBuckets - 1)];
    }
    const f64 expected_float = static_cast<f64>(kFloatSamples) / static_cast<f64>(kBuckets);
    f64 chi2_f64 = 0.0;
    for (usize c : f64_bins) {
        const f64 diff = static_cast<f64>(c) - expected_float;
        chi2_f64 += (diff * diff) / expected_float;
    }
    const f64 mean_f64 = sum_f64 / static_cast<f64>(kFloatSamples);
    CHECK(mean_f64 > 0.49);
    CHECK(mean_f64 < 0.51);
    CHECK(chi2_f64 < 45.0);

    // 3. Chi-squared uniformity for rejection-sampled non-power-of-two range(0, 9)
    constexpr usize kRangeSamples = 60000;
    std::array<usize, 10> range_bins{};
    for (usize i = 0; i < kRangeSamples; ++i) {
        const u64 r = rng.Range(0u, 9u);
        REQUIRE(r <= 9u);
        ++range_bins[static_cast<usize>(r)];
    }
    const f64 expected_range = static_cast<f64>(kRangeSamples) / 10.0;
    f64 chi2_range = 0.0;
    for (usize c : range_bins) {
        const f64 diff = static_cast<f64>(c) - expected_range;
        chi2_range += (diff * diff) / expected_range;
    }
    CHECK(chi2_range < 35.0);
}

TEST_CASE("rng: test_philox4x32_10") {
    Philox4x3210 seq{0xDEADBEEFCAFEBABEULL};
    std::vector<Philox4x3210::Block> blocks;
    blocks.reserve(16);
    for (int i = 0; i < 16; ++i) {
        blocks.push_back(seq.NextBlock());
    }

    // Counter seek must jump directly to the exact same block.
    Philox4x3210 seeker{0xDEADBEEFCAFEBABEULL};
    seeker.Seek(10);
    REQUIRE_MESSAGE(seeker.NextBlock() == blocks[10], "Philox4x32_10 seek(10) block mismatch");
    seeker.Seek(0);
    REQUIRE_MESSAGE(seeker.NextBlock() == blocks[0], "Philox4x32_10 seek(0) block mismatch");

    // Stateless eval matches stateful next_block.
    const auto direct = Philox4x3210::Eval({7u, 0u, 0u, 0u}, seeker.GetKey());
    REQUIRE_MESSAGE(direct == blocks[7], "Philox4x32_10 static eval mismatch");
}

TEST_CASE("rng: test_chacha8") {
    ChaCha8 a{0x123456789ABCDEF0ULL};
    ChaCha8 b{0x123456789ABCDEF0ULL};

    // Consume an odd number of 32-bit words (mid-block)
    for (int i = 0; i < 23; ++i) {
        REQUIRE_MESSAGE(a.NextU32() == b.NextU32(), "ChaCha8 determinism failed");
    }

    // Save mid-block state, advance, then restore and verify exact replay.
    const ChaCha8::State saved = a.SaveState();
    std::array<u64, 32> expected{};
    for (u64& v : expected) v = a.NextU64();

    ChaCha8 restored{0ULL};
    restored.RestoreState(saved);
    for (u64 v : expected) {
        REQUIRE_MESSAGE(restored.NextU64() == v, "ChaCha8 state roundtrip replay mismatch");
    }
}

TEST_CASE("rng: test_rng_hub_isolation") {
    RNGHub hub1{77777ULL};
    RNGHub hub2{77777ULL};

    // Advance fx_cosmetic heavily on hub1 only; battle & drops must remain 100% unaffected!
    for (int i = 0; i < 500; ++i) {
        (void)hub1.FxCosmetic().NextU64();
    }

    for (int i = 0; i < 32; ++i) {
        REQUIRE_MESSAGE(hub1.Battle().NextU64() == hub2.Battle().NextU64(), "battle stream affected by fx_cosmetic");
        REQUIRE_MESSAGE(hub1.Encounter().NextU64() == hub2.Encounter().NextU64(), "encounter stream mismatch");
        REQUIRE_MESSAGE(hub1.Drops().NextU64() == hub2.Drops().NextU64(), "drops stream mismatch");
        REQUIRE_MESSAGE(hub1.Ai().NextU64() == hub2.Ai().NextU64(), "ai stream mismatch");
        REQUIRE_MESSAGE(hub1.Minigame().NextU64() == hub2.Minigame().NextU64(), "minigame stream mismatch");
    }

    // Distinct streams must not share identical sequences.
    RNGHub hub3{77777ULL};
    REQUIRE_MESSAGE(hub3.Battle().NextU64() != hub3.Drops().NextU64(), "battle and drops streams collided");

    // Arbitrary custom StrID streams are deterministic and isolated.
    const u64 custom1 = hub1.Stream("weather_table"_id).NextU64();
    const u64 custom2 = hub2.Stream("weather_table"_id).NextU64();
    REQUIRE_MESSAGE(custom1 == custom2, "custom StrID stream not deterministic");

    // Domain-separated split_stream() from RNGHub is deterministic and isolated.
    Xoshiro256PlusPlus split1 = hub1.SplitStream("procedural_dungeon"_id);
    Xoshiro256PlusPlus split2 = hub2.SplitStream("procedural_dungeon"_id);
    Xoshiro256PlusPlus split3 = hub1.SplitStream(u64{42});
    CHECK(split1.NextU64() == split2.NextU64());
    CHECK(split1.GetState() != split3.GetState());

    // Reseed restores initial sequences.
    hub1.Reseed(77777ULL);
    RNGHub fresh{77777ULL};
    REQUIRE_MESSAGE(hub1.Battle().NextU64() == fresh.Battle().NextU64(), "RNGHub reseed failed");

    // Canonical deterministic serialize_streams / deserialize_streams round-trip (independent of creation order).
    RNGHub ordered_a{998877ULL};
    (void)ordered_a.Stream("alpha"_id).NextU64();
    (void)ordered_a.Stream("beta"_id).NextU64();
    RNGHub ordered_b{998877ULL};
    (void)ordered_b.Stream("beta"_id).NextU64();
    (void)ordered_b.Stream("alpha"_id).NextU64();
    const auto bytes_a = ordered_a.SerializeStreams();
    const auto bytes_b = ordered_b.SerializeStreams();
    REQUIRE(bytes_a == bytes_b);
    RNGHub restored{123ULL};
    REQUIRE(restored.DeserializeStreams(998877ULL, bytes_a));
    CHECK(restored.MasterSeed() == 998877ULL);
    CHECK(restored.Stream("alpha"_id).NextU64() == ordered_a.Stream("alpha"_id).NextU64());
    CHECK(restored.Stream("beta"_id).NextU64() == ordered_a.Stream("beta"_id).NextU64());
}

} // namespace
