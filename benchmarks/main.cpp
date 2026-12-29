#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wconversion"
  #pragma GCC diagnostic ignored "-Wsign-conversion"
#endif

#define ANKERL_NANOBENCH_IMPLEMENT
#include <nanobench.h>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic pop
#endif

#include <exception>
#include <iostream>

void BenchArena(ankerl::nanobench::Bench& bench);
void BenchMath();
void BenchSlotMap(ankerl::nanobench::Bench& bench);
void BenchAllocators();
void BenchHashMaps();
void BenchSimd();
void BenchAudioSimd();
void BenchAudioEngineReverb();
void BenchSpuSynth();
void BenchSimRuntimeTick();
void BenchRngModBagEventAndHostAbi();
void BenchFrameArenaUiAndBatching();
void BenchBoundedLruVsUncached();
void BenchRhiCoalescedAndDedup();
void BenchRewindCompression();
void BenchSha256AndVfs();
void BenchMdecAndScaling();

int main() {
    try {
        BenchAllocators();
        BenchMath();
        {
            ankerl::nanobench::Bench arena_bench;
            BenchArena(arena_bench);
        }
        {
            ankerl::nanobench::Bench slot_bench;
            BenchSlotMap(slot_bench);
        }
        BenchHashMaps();
        BenchSimd();
        BenchAudioSimd();
        BenchAudioEngineReverb();
        BenchSpuSynth();
        BenchSimRuntimeTick();
        BenchRngModBagEventAndHostAbi();
        BenchFrameArenaUiAndBatching();
        BenchBoundedLruVsUncached();
        BenchRhiCoalescedAndDedup();
        BenchRewindCompression();
        BenchSha256AndVfs();
        BenchMdecAndScaling();
    } catch (const std::exception& err) {
        std::cerr << "benchmark failed: " << err.what() << '\n';
        return 1;
    }
    return 0;
}
