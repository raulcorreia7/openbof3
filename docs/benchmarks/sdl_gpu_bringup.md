# SDL_GPU & shaderc SPIR-V Bring-Up Report (`BOF-262`)

Empirical hardware measurements captured on Linux (`x86_64`, `SDL3 3.4.22`, `shaderc 2026.4.1`, `spirv-val`) using the `linux-sdl-gpu` CMake preset (`ENGINE_RHI_BACKEND=sdl_gpu`, `SDL_VIDEODRIVER=offscreen`, `SDL_AUDIO_DRIVER=dummy`, `DISPLAY` and `WAYLAND_DISPLAY` unset).

## 1. Real GLSL 450 -> SPIR-V Compilation (`engine/slang` + `shaderc`)

| Metric                                               |      Measured Value | Notes                                                  |
| ---------------------------------------------------- | ------------------: | ------------------------------------------------------ |
| Cold compile (VS + FS GLSL 450 -> Vulkan 1.2 SPIR-V) |       **235.07 ms** | `vs_bytes = 748`, `fs_bytes = 312`, magic `0x07230203` |
| Cold-process disk `.pso` cache hit (VS + FS)         |        **0.057 ms** | Fresh `ShaderCache` instance (~4,100x speedup)         |
| `spirv-val --target-env vulkan1.2` validation        | **PASS (0 errors)** | Both VS and FS modules validated                       |
| `ShaderTarget::Dxil` request                         |  **Explicit error** | Honestly returns `std::unexpected` until DXC is wired  |

## 2. Real `SDL_GPU` Offscreen Triangle Render & Pixel Readback (`engine/rhi`)

| Metric                                                                     |           Measured Value | Notes                                                                       |
| -------------------------------------------------------------------------- | -----------------------: | --------------------------------------------------------------------------- |
| Active `SDL_GPU` driver (`SDL_GetGPUDeviceDriver`)                         |             **`vulkan`** | Headless Vulkan ICD via `SDL_VIDEODRIVER=offscreen` (zero X11/Wayland/Xvfb) |
| Render pass + `SDL_DownloadFromGPUTexture` readback (`64x64` `RGBA8Unorm`) |         **0.25–0.93 ms** | Includes `SDL_SubmitGPUCommandBuffer` + `SDL_WaitForGPUFences`              |
| Corner pixel `(0, 0)` readback                                             |  **`(16, 24, 48, 255)`** | Exact match to clear color `(16, 24, 48, 255)`                              |
| Center pixel `(32, 32)` readback                                           | **`(240, 96, 32, 255)`** | Exact match to drawn triangle color `(240, 96, 32, 255)`                    |
| `ZeroFrameAllocations` (120 steady-state frames)                           |        **0 heap allocs** | Verified in `linux-sdl-gpu` and `linux-debug`                               |

## 3. Headless Video Driver Finding

- `SDL_VIDEODRIVER=dummy`: `SDL_CreateGPUDevice` returns `nullptr` (`No supported SDL_GPU backend found!`) because SDL3's `dummy` video driver does not expose Vulkan.
- `SDL_VIDEODRIVER=offscreen`: `SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, nullptr)` succeeds natively with the host Vulkan ICD (`driver=vulkan`) while keeping `DISPLAY` and `WAYLAND_DISPLAY` unset and opening zero host windows.
- `linux-sdl-gpu` CTest preset sets `SDL_VIDEODRIVER=offscreen` alongside `SDL_AUDIO_DRIVER=dummy`, `PULSE_SERVER=/dev/null`, `PIPEWIRE_REMOTE=/dev/null`, `DISPLAY=""`, and `WAYLAND_DISPLAY=""`.

## 4. Layer Isolation Proof (`readelf -d`)

In **both** `linux-debug` (`ENGINE_RHI_BACKEND=null`) and `linux-sdl-gpu` (`ENGINE_RHI_BACKEND=sdl_gpu`):

- `openbof3_headless` links `engine::rhi_null` -> **0 `libSDL3`** dependency.
- `game.so` (`libbof3_game.so` symlink) links `openbof3::sdk_api` (no `engine::rhi`) -> **0 `libSDL3`**, **0 `sdk_content_retail`**, **0 `game_legacy.so`**.
- `libengine_core.so` and `libengine_sim.so` -> **0 `libSDL3`**.
