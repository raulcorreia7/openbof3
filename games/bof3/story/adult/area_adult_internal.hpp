#pragma once

// [bof3:area.adult_internal] Clean-room internal adult area descriptors (AREA105..AREA200).
#include <bof3/story/adult/area_adult.hpp>

namespace bof3::story::internal {

void EmitDesertCompassOverlay(const DesertNavState& nav, PsxPrimEmitter* emitter);

} // namespace bof3::story::internal
