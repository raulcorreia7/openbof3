#pragma once

// Public SDK re-export of the game-agnostic interactive host bridge.

#include <engine/sim/host_bridge.hpp>

namespace openbof {

using sim::AudioTrigger;
using sim::ContentPackage;
using sim::HostBridge;
using sim::HostInputBits;
using sim::InputSnapshot;
using sim::LoadContent;
using sim::RenderFrameOutput;
using sim::RenderImage;
using sim::RenderLabel;
using sim::RenderQuad2D;
using sim::RenderTriangle;

} // namespace openbof
