#pragma once

#include <engine/core/types.hpp>

namespace web {

using FrameCallback = void (*)(void* user_data);

// Emscripten maps all stderr output to console.error regardless of severity.
void InstallConsoleLogSink() noexcept;

enum class SaveSync : core::u8 { Load, Persist };

// Reports whether the host scheduled a browser transaction. MEMFS remains usable without IndexedDB.
bool SyncSaveStorage(SaveSync operation) noexcept;

// Returns true when running in a browser exposing navigator.gpu (WebGPU capability hint).
bool DetectWebGpuSupport() noexcept;

// Starts or stops the browser requestAnimationFrame loop via Emscripten.
void StartMainLoop(FrameCallback callback, void* user_data) noexcept;
void StopMainLoop() noexcept;

} // namespace web
