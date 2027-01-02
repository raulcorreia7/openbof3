#pragma once

#include <engine/core/types.hpp>

namespace web {

using FrameCallback = void (*)(void* user_data);

// Emscripten maps all stderr output to console.error regardless of severity.
void InstallConsoleLogSink() noexcept;

// Mounts /saves on IDBFS when running in a browser, falling back cleanly to MEMFS under Node.js.
bool MountIdbfsSaves() noexcept;

// Flushes /saves to IndexedDB when IDBFS is mounted; no-op under MEMFS.
void SyncIdbfsSaves() noexcept;

// Returns true when running in a browser exposing navigator.gpu (WebGPU capability hint).
bool DetectWebGpuSupport() noexcept;

// Starts or stops the browser requestAnimationFrame loop via Emscripten.
void StartMainLoop(FrameCallback callback, void* user_data) noexcept;
void StopMainLoop() noexcept;

} // namespace web
