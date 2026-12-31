#pragma once

// Public SDK re-export of the game-agnostic interactive host bridge.

#include <engine/sim/host_bridge.hpp>

namespace sdk {

using sim::AudioTrigger;
using sim::CachedResourceIndex;
using sim::ContentPackage;
using sim::HostBridge;
using sim::HostInputBits;
using sim::InputSnapshot;
using sim::kUnboundedSceneCache;
using sim::LoadContent;
using sim::LocalLight;
using sim::RenderFrameOutput;
using sim::RenderImage;
using sim::RenderLabel;
using sim::RenderQuad2D;
using sim::RenderTriangle;
using sim::SceneCamera;
using sim::SceneMesh;
using sim::SceneSprite;
using sim::SceneTexture;
using sim::ShadowCaster;
using sim::UiActionEvent;
using sim::VfxCue;

} // namespace sdk
