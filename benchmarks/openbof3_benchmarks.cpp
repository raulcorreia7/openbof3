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
void BenchEcs(ankerl::nanobench::Bench& bench);
void BenchDispatch(ankerl::nanobench::Bench& bench);
void BenchScriptFields(ankerl::nanobench::Bench& bench);
void BenchAllocators();
void BenchHashMaps();
void BenchSimd();
void BenchAudioSimd();
void BenchAudioEngineReverb();
void BenchSpuSynth();
void BenchSimWorldTick();
void BenchFrameArenaUiAndBatching();
void BenchBoundedLruVsUncached();
void BenchRhiCoalescedAndDedup();
void BenchAsyncSnapshotCompression();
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
            ankerl::nanobench::Bench ecs;
            BenchEcs(ecs);
        }
        {
            ankerl::nanobench::Bench dispatch;
            BenchDispatch(dispatch);
        }
        {
            ankerl::nanobench::Bench fields;
            BenchScriptFields(fields);
        }
        BenchHashMaps();
        BenchSimd();
        BenchAudioSimd();
        BenchAudioEngineReverb();
        BenchSpuSynth();
        BenchSimWorldTick();
        BenchFrameArenaUiAndBatching();
        BenchBoundedLruVsUncached();
        BenchRhiCoalescedAndDedup();
        BenchAsyncSnapshotCompression();
        BenchMdecAndScaling();
    } catch (const std::exception& err) {
        std::cerr << "benchmark failed: " << err.what() << '\n';
        return 1;
    }
    return 0;
}
