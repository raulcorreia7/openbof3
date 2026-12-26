#pragma once

// Public Engine SDK UI (Flexbox + HarfBuzz/FreeType shaping + DebugHud) and Audio (AudioSynthNode) surface.

#include <engine/client/audio.hpp>
#include <engine/client/facial_anim.hpp>
#include <engine/client/ui.hpp>

#include <sdk/types.hpp>

namespace sdk {

using ::AudioSynthNode;
using ::AudioSynthRenderFn;

using client::BitmapFontDesc;
using client::ComputeFlexboxLayout;
using client::DebugHUDContext;
using client::DebugHUDRegistry;
using client::DecodeAudioMemory;
using client::FacialMood;
using client::FacialRig;
using client::FlexAlign;
using client::FlexDirection;
using client::FlexJustify;
using client::GamepadState;
using client::ShapedGlyph;
using client::ShapedRun;
using client::SoundWorld;
using client::TextShaper;
using client::UINode;
using client::UIRect;
using client::UIStyle;
using client::Viseme;
using core::AudioClip;

} // namespace sdk
