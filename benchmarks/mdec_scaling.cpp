#include <engine/core/scalars.hpp>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wconversion"
  #pragma GCC diagnostic ignored "-Wsign-conversion"
#endif

#include <nanobench.h>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic pop
#endif

#if defined(ENGINE_BENCH_HAS_CODECS)
  #include <bof3/assets/codecs/mdec.hpp>
#endif
#if defined(ENGINE_BENCH_HAS_SCALING)
  #include <engine/sim/scaling/formulas.hpp>
#endif

#include <iostream>
#include <vector>

namespace {

using namespace core;
namespace nb = ankerl::nanobench;

#if defined(ENGINE_BENCH_HAS_CODECS)
std::vector<byte> MakeBenchMdecFrame(u16 width, u16 height) {
    const usize mb_cols = width / 16u;
    const usize mb_rows = height / 16u;
    const usize blocks = mb_cols * mb_rows * 6u;
    std::vector<u16> words{};
    words.reserve(blocks * 6u);
    u32 bit_buf = 0u;
    u32 bit_count = 0u;
    const auto push_bits = [&](u32 val, u32 bits) {
        bit_buf = (bit_buf << bits) | (val & ((1u << bits) - 1u));
        bit_count += bits;
        while (bit_count >= 16u) {
            bit_count -= 16u;
            words.push_back(static_cast<u16>((bit_buf >> bit_count) & 0xFFFFu));
        }
    };
    for (usize b = 0u; b < blocks; ++b) {
        const u32 dc = (b % 6u) >= 2u ? static_cast<u32>((b * 7u) & 0x7Fu) : 16u;
        push_bits(dc, 10u);
        // Emit several short AC coefficients per block to exercise full 2D IDCT columns & rows.
        push_bits(0x03u, 2u);
        push_bits(0u, 1u);
        push_bits(0x04u, 4u);
        push_bits(1u, 1u);
        push_bits(0x05u, 4u);
        push_bits(0u, 1u);
        push_bits(0x06u, 5u);
        push_bits(1u, 1u);
        push_bits(0x02u, 2u); // EOB
    }
    if (bit_count > 0u) words.push_back(static_cast<u16>((bit_buf << (16u - bit_count)) & 0xFFFFu));

    std::vector<byte> bs(8u + words.size() * 2u);
    const auto put16 = [&](usize off, u16 v) {
        bs[off] = static_cast<byte>(v & 0xFFu);
        bs[off + 1u] = static_cast<byte>(v >> 8u);
    };
    put16(0u, static_cast<u16>(words.size()));
    put16(2u, 0x3800u);
    put16(4u, 2u);
    put16(6u, 2u);
    for (usize i = 0u; i < words.size(); ++i) put16(8u + i * 2u, words[i]);
    return bs;
}
#endif

} // namespace

void BenchMdecAndScaling() {
    std::cout << "\n=== 5. MDEC 320x240 Frame Decode & Scaling Hot Path ===\n";
#if defined(ENGINE_BENCH_HAS_CODECS)
    constexpr u16 kW = 320u;
    constexpr u16 kH = 240u;
    const auto frame_bs = MakeBenchMdecFrame(kW, kH);
    std::vector<byte> rgba(usize{kW} * usize{kH} * 4u);
    nb::Bench mdec_bench;
    mdec_bench.title("MDEC DecodeFrame 320x240").unit("frame").warmup(10).minEpochIterations(50);
    mdec_bench.run("MDEC DecodeFrame 320x240 RGBA8 (AC+IDCT+YCbCr)", [&] {
        const auto res = bof3::assets::codecs::mdec::DecodeFrame(frame_bs, kW, kH, rgba);
        nb::doNotOptimizeAway(res.has_value());
        nb::doNotOptimizeAway(rgba.data());
    });
#endif
#if defined(ENGINE_BENCH_HAS_SCALING)
    nb::Bench scale_bench;
    scale_bench.title("Scaling DT 0..20 Evaluation").unit("eval").warmup(100).minEpochIterations(2000);
    scale_bench.run("ComputeEncounterSpawnChances + RollDynamicReinforcementCount (DT 0..20)", [&] {
        i64 acc = 0;
        for (i32 dt = 0; dt <= 20; ++dt) {
            const auto chances = sim::scaling::ComputeEncounterSpawnChances(0, 0, 0, 20, dt,
                                                                            sim::scaling::kEnemyPackAdaptive);
            acc += chances[3] + sim::scaling::RollDynamicReinforcementCount(dt, dt * 97 + 1, 1);
        }
        nb::doNotOptimizeAway(acc);
    });
#endif
}
