#pragma once

// Unified platform host umbrella: OS VM/heap memory, SDL3 windowing,
// SDL_AudioStream pull-callback AudioOutputDevice, and OS-native FileWatcher.

#include <engine/platform/image_io.hpp>
#include <engine/platform/paths.hpp>
#include <engine/platform/sdl/audio_device.hpp>
#include <engine/platform/sdl/window.hpp>
#include <engine/platform/vm.hpp>
#include <engine/platform/watch/file_watcher.hpp>

namespace platform::sdl {
using platform::AudioDeviceConfig;
using platform::AudioOutputDevice;
using platform::DisplayMetrics;
using platform::HeadlessWindowHost;
using platform::MouseState;
using platform::RawGamepadState;
using platform::SdlWindowHost;
using platform::VSyncMode;
using platform::WindowDesc;
} // namespace platform::sdl

namespace platform::watch {
using platform::MakeNativeFileWatcher;
using platform::MakePollingFileWatcher;
using platform::OpenDirectoryWatcher;
using platform::PollFileWatcher;
} // namespace platform::watch
