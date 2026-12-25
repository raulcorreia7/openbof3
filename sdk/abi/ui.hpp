#pragma once

// Public OpenBOF3 SDK UI (Flexbox + HarfBuzz/FreeType shaping + DebugHud) and Audio (AudioSynthNode) surface.

#include <engine/client/audio.hpp>
#include <engine/client/facial_anim.hpp>
#include <engine/client/notification_center.hpp>
#include <engine/client/ui.hpp>
#include <engine/client/ui_backend.hpp>
#include <openbof/sdk/types.hpp>

namespace openbof {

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
using client::IUIBackend;
using client::NotificationCenter;
using client::NotificationEntry;
using client::NotificationRequest;
using client::NotificationSeverity;
using client::ShapedGlyph;
using client::ShapedRun;
using client::SoundWorld;
using client::TextShaper;
using client::UIInputEvent;
using client::UIInputKind;
using client::UINode;
using client::UIRect;
using client::UIRenderTarget;
using client::UIStyle;
using client::UIThemeSpec;
using client::Viseme;
using core::AudioClip;

} // namespace openbof
