#pragma once

// Unified platform host umbrella: OS VM/heap memory, SDL3 windowing, StrID InputController,
// SDL_AudioStream pull-callback AudioOutputDevice with DRC, and OS-native FileWatcher.

#include <engine/platform/memory/memory.hpp>

#include <platform/audio_device.hpp>
#include <platform/file_watcher.hpp>
#include <platform/input_controller.hpp>
#include <platform/window.hpp>

namespace platform::sdl {
using platform::AnalogInputState;
using platform::AudioDeviceConfig;
using platform::AudioOutputDevice;
using platform::DisplayMetrics;
using platform::HeadlessWindowHost;
using platform::InputController;
using platform::IWindowHost;
using platform::MouseState;
using platform::RawGamepadState;
using platform::SdlWindowHost;
using platform::WindowDesc;
} // namespace platform::sdl

namespace platform::watch {
using platform::MakeNativeFileWatcher;
using platform::MakePollingFileWatcher;
using platform::OpenDirectoryWatcher;
using platform::PollFileWatcher;
} // namespace platform::watch
