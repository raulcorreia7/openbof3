#pragma once

// Umbrella header for core client presentation, FrameGraph, interpolation, and post-FX APIs.

#include <engine/client/audio/audio.hpp>
#include <engine/client/editor/platform.hpp>
#include <engine/client/render/brightmap.hpp>
#include <engine/client/render/display_layout.hpp>
#include <engine/client/render/error_assets.hpp>
#include <engine/client/render/frame_graph.hpp>
#include <engine/client/render/hd2d_post.hpp>
#include <engine/client/render/interpolation.hpp>
#include <engine/client/render/particles.hpp>
#include <engine/client/render/pixel_aa.hpp>
#include <engine/client/render/postfx_presets.hpp>
#include <engine/client/render/shader_library.hpp>
#include <engine/client/render/sprite_shadow.hpp>
#include <engine/client/render/visual_registry.hpp>
#include <engine/client/render/weather_presets.hpp>
#include <engine/client/ui/ui.hpp>

namespace client::render {
using client::DisplayInput;
using client::FixedTimestepClock;
using client::FrameGraph;
using client::FrameSchedule;
using client::Hd2dPostConfig;
using client::LateLatchInput;
using client::VisualRegistry;
using client::WeatherKind;
using client::WidescreenLayout;
} // namespace client::render

namespace client::audio {
using client::AudioMeterSnapshot;
using client::DecodeAudioMemory;
using client::SoundWorld;
using client::VoiceHandle;
} // namespace client::audio

namespace client::ui {
using client::ArenaUIDrawList;
} // namespace client::ui

namespace client::editor {
using client::HeadlessPlatform;
using client::InputActionMap;
using client::IWindowPlatform;
using client::SDLWindowPlatform;
} // namespace client::editor
