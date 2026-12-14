# SIMD Benchmarks (`linux-release`)

Measured with `ankerl::nanobench v4.3.11` + Google Highway (`libhwy 1.4.0`, `./build/linux-release/benchmarks/openbof3_benchmarks`, GCC 16.2.1, `RelWithDebInfo`).

## 65,536 `float32` Transform Lerp (`a + (b - a) * alpha`)

| Implementation                           |     ns/batch |        batch/s |   ins/batch |  cyc/batch |   Speedup |
| ---------------------------------------- | -----------: | -------------: | ----------: | ---------: | --------: |
| Scalar loop                              |    24,366.40 |      41,040.12 |     589,836 |    103,005 |     1.00x |
| Google Highway (`hwy::ScalableTag<f32>`) | **9,751.75** | **102,545.71** | **245,768** | **41,336** | **2.50x** |

## Policy

Google Highway (`libhwy`) delivers a verified **2.50x** speedup (2.40x fewer instructions) on contiguous float32 batch interpolation/transform loops while degrading cleanly to portable scalar fallback when `libhwy` is absent.
