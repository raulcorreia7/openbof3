#pragma once

#include <engine/base/types.hpp>

namespace web {

using FrameCallback = void (*)(void* user_data);

// Mounts /saves on IDBFS when running in a browser, falling back cleanly to MEMFS under Node.js.
bool MountIdbfsSaves() noexcept;

// Flushes /saves to IndexedDB when IDBFS is mounted; no-op under MEMFS.
void SyncIdbfsSaves() noexcept;

// Starts or stops the browser requestAnimationFrame loop via Emscripten.
void StartMainLoop(FrameCallback callback, void* user_data) noexcept;
void StopMainLoop() noexcept;

} // namespace web
