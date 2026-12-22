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

void bench_arena(ankerl::nanobench::Bench& bench);
void bench_math();
void bench_ecs(ankerl::nanobench::Bench& bench);
void bench_dispatch(ankerl::nanobench::Bench& bench);
void bench_script_fields(ankerl::nanobench::Bench& bench);
void bench_allocators();
void bench_hash_maps();
void bench_simd();
void bench_audio_simd();
void bench_audio_engine_reverb();
void bench_sim_world_tick();
void bench_frame_arena_ui_and_batching();
void bench_bounded_lru_vs_uncached();
void bench_rhi_coalesced_and_dedup();
void bench_async_snapshot_compression();

int main() {
    try {
        bench_allocators();
        bench_math();
        {
            ankerl::nanobench::Bench arena_bench;
            bench_arena(arena_bench);
        }
        {
            ankerl::nanobench::Bench ecs;
            bench_ecs(ecs);
        }
        {
            ankerl::nanobench::Bench dispatch;
            bench_dispatch(dispatch);
        }
        {
            ankerl::nanobench::Bench fields;
            bench_script_fields(fields);
        }
        bench_hash_maps();
        bench_simd();
        bench_audio_simd();
        bench_audio_engine_reverb();
        bench_sim_world_tick();
        bench_frame_arena_ui_and_batching();
        bench_bounded_lru_vs_uncached();
        bench_rhi_coalesced_and_dedup();
        bench_async_snapshot_compression();
    } catch (const std::exception& err) {
        std::cerr << "benchmark failed: " << err.what() << '\n';
        return 1;
    }
    return 0;
}
