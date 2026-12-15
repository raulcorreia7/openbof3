#pragma once

// Public SDK re-export of the game-agnostic interactive host bridge.

#include <engine/sim/host_bridge.hpp>

namespace openbof3::sdk {

using engine::sim::AudioTrigger;
using engine::sim::ContentPackage;
using engine::sim::HostBridge;
using engine::sim::HostInputBits;
using engine::sim::InputSnapshot;
using engine::sim::LoadContent;
using engine::sim::RenderFrameOutput;
using engine::sim::RenderImage;
using engine::sim::RenderLabel;
using engine::sim::RenderQuad2D;
using engine::sim::RenderTriangle;

} // namespace openbof3::sdk
