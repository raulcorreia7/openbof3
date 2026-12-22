#pragma once

// Public OpenBOF3 SDK UI (Flexbox + HarfBuzz/FreeType shaping + DebugHud) and Audio (AudioSynthNode) surface.

#include <engine/client/audio.hpp>
#include <engine/client/ui.hpp>
#include <openbof/sdk/types.hpp>

namespace openbof {

using ::AudioSynthNode;
using ::AudioSynthRenderFn;

using audio::AudioClip;
using audio::AudioEngine;
using audio::decode_audio_memory;
using client::BitmapFontDesc;
using client::compute_flexbox_layout;
using client::DebugHUDContext;
using client::DebugHUDRegistry;
using client::FlexAlign;
using client::FlexDirection;
using client::FlexJustify;
using client::GamepadState;
using client::ShapedGlyph;
using client::ShapedRun;
using client::TextShaper;
using client::UINode;
using client::UIRect;
using client::UIStyle;

} // namespace openbof
