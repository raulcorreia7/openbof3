#pragma once

// Public OpenBOF3 SDK UI (Flexbox + HarfBuzz/FreeType shaping + DebugHud) and Audio (AudioSynthNodeV1) surface.

#include <engine/client/audio.hpp>
#include <engine/client/ui.hpp>
#include <openbof3/sdk/types.hpp>

namespace openbof3::sdk {

using ::AudioSynthNodeV1;
using ::AudioSynthRenderFn;

using engine::client::AudioClip;
using engine::client::AudioEngine;
using engine::client::BitmapFontDesc;
using engine::client::compute_flexbox_layout;
using engine::client::DebugHudContext;
using engine::client::DebugHudRegistry;
using engine::client::decode_audio_memory;
using engine::client::FlexAlign;
using engine::client::FlexDirection;
using engine::client::FlexJustify;
using engine::client::GamepadState;
using engine::client::ShapedGlyph;
using engine::client::ShapedRun;
using engine::client::TextShaper;
using engine::client::UiNode;
using engine::client::UiRect;
using engine::client::UiStyle;

} // namespace openbof3::sdk
