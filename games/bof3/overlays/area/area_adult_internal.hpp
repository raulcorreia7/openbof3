#pragma once

#include <bof3/overlays/area/area_adult.hpp>

namespace bof3::overlays::detail {

void EmitDesertCompassOverlay(const DesertNavState& nav, PsxPrimEmitter* emitter);

} // namespace bof3::overlays::detail
