# Audio Mixing SIMD Benchmark Report (`BOF-239`)

Empirical `ankerl::nanobench` comparison of stereo interleaved `float32` mix-add (`dst[i] += src[i] * gain`) for 16,384 stereo frames (32,768 float32 samples) under `linux-release` (`-O2 -g -DNDEBUG`, portable x86-64 baseline binary with **zero** global `-march`/`-mavx2`/`-mavx512` flags).

## Current runtime SIMD (`SDL3/AVX2`)

Current `openbof_benchmarks` Release measurements for `client::mix_add_stereo_simd` and `AudioEngine::render_audio_frames` (8 stereo voices, 0 xruns):

| Workload                                         | SIMD / Rendered |      Baseline | Speedup |
| ------------------------------------------------ | --------------: | ------------: | ------: |
| `mix_add_stereo_simd` (512 frames)               |      `40.51 ns` |    `69.97 ns` | `1.73x` |
| `mix_add_stereo_simd` (16,384 frames)            |   `1,430.85 ns` | `1,788.99 ns` | `1.25x` |
| `AudioEngine::render_audio_frames` (256f dry)    |     `474.39 ns` |           N/A | 0 xruns |
| `AudioEngine::render_audio_frames` (256f reverb) |     `823.84 ns` |           N/A | 0 xruns |
| `AudioEngine::render_audio_frames` (512f reverb) |   `1,480.18 ns` |           N/A | 0 xruns |

## Historical Google Highway comparison

## Runtime Dispatch Target

`engine::client::mix_add_stereo_simd` (`engine/client/src/audio/audio_simd.cpp`) uses Google Highway multi-target dynamic dispatch (`hwy/foreach_target.h` + `HWY_EXPORT` + `HWY_DYNAMIC_DISPATCH`) so SSE2, SSE4.1, AVX2, AVX-512, NEON, and SVE execute automatically on host CPUs while keeping the base binary 100% portable.

- **Measured Host Active Target**: `AVX3_ZEN4` (512-bit AVX-512 FMA via `HWY_DYNAMIC_DISPATCH`)

## Results (`16k Stereo Frames Mix-Add`)

| Implementation                                      |   ns/batch |      batch/s |    ins/batch |   cyc/batch |     Speedup |
| --------------------------------------------------- | ---------: | -----------: | -----------: | ----------: | ----------: |
| Scalar C++23 stereo mix-add (`-O2`)                 | `6,792.75` | `147,215.76` | `180,235.03` | `29,137.72` |     `1.00x` |
| Google Highway `HWY_DYNAMIC_DISPATCH` (`AVX3_ZEN4`) | `1,382.79` | `723,173.01` |  `12,343.01` |  `5,913.63` | **`4.91x`** |

## Conclusion

- `HWY_DYNAMIC_DISPATCH` delivers a **`4.91x` wall-time speedup** (`14.6x` reduction in retired instructions) on the real-time stereo voice mixing hot path without emitting non-portable compile-time ISA flags.
- Verified with `engine_client_audio_test` across `linux-debug`, `linux-release`, `linux-asan`, and `linux-tsan` (**0 RT-thread allocations**, **0 xruns**, TSan-clean SPSC command ring).
