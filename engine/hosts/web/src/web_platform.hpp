#pragma once

#include <engine/base/types.hpp>

namespace web {

using FrameCallback = void (*)(void* user_data);

// Mounts /saves on IDBFS when running in a browser, falling back cleanly to MEMFS under Node.js.
bool mount_idbfs_saves() noexcept;

// Flushes /saves to IndexedDB when IDBFS is mounted; no-op under MEMFS.
void sync_idbfs_saves() noexcept;

// Starts or stops the browser requestAnimationFrame loop via Emscripten.
void start_main_loop(FrameCallback callback, void* user_data) noexcept;
void stop_main_loop() noexcept;

} // namespace web
