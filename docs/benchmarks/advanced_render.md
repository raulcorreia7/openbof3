# Advanced HD-2D & GI Rendering CPU-Reference Benchmarks (`BOF-249` / `O15`)

> **Scope notice**: These are **CPU-reference / `null` RHI / `NullIR` headless CI test-seam measurements ONLY** — NOT Vulkan, Hardware RTX, or Slang/SPIR-V GPU benchmarks. Hardware GPU benchmarks will be recorded separately once the real GPU backend lands (`BOF-262+`).

Empirical headless CPU-reference measurements captured from `engine_client_advanced_render_test` (`doctest v2.5.3`, `linux-debug`, dummy audio/display isolation) and `engine_core_zero_frame_alloc_test`:

| Subsystem / Metric                        | Workload                                                        | Target Budget              | Measured (`linux-debug`)                    | Status |
| ----------------------------------------- | --------------------------------------------------------------- | -------------------------- | ------------------------------------------- | ------ |
| Clustered Forward+ Light Culling          | 144 dynamic lights, `16 x 9 x 24` froxels (`8,233` assignments) | Uncapped (`>= 100` lights) | `0.611 ms`                                  | PASS   |
| Tier 1 Compute Radiance Cascades GI       | 3 cascades, 144 lights + emissive emitters                      | `<= 8.3 ms` (120 fps)      | `0.198 ms` (`0.809 ms` combined w/ culling) | PASS   |
| Tier 2 Hardware RTX Live Toggle           | `RadianceCascades` <-> `HardwareRtx` on live `rhi::Device`      | Zero restart               | `0.0074 ms`                                 | PASS   |
| Mod-Injectable Slang Post-Pass Hot Reload | Invalidate + recompile + `FrameGraph` rebuild/execute           | `< 100 ms`                 | `0.0161 ms`                                 | PASS   |
| Steady-State Frame Allocations            | 120 frames after warmup (`engine_core_zero_frame_alloc`)        | `0` allocs/frame           | `0` allocs                                  | PASS   |

## Verification Reference

- Implementation: [`advanced_render.hpp`](../../engine/client/include/engine/client/advanced_render.hpp), [`advanced_render.cpp`](../../engine/client/src/render/advanced_render.cpp), [`rhi.hpp`](../../engine/rhi/include/engine/rhi/rhi.hpp)
- Test suite: [`advanced_render_test.cpp`](../../engine/client/tests/advanced_render_test.cpp) (`4` test cases, `26` assertions under `doctest v2.5.3`)
