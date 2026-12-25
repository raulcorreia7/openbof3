#pragma once

// [bof3:area.adult_internal] Source: AREA105..AREA200 (emi/area/area105..200/00 :: AdultAreaDescriptor)
#include <bof3/story/adult/area_adult.hpp>

namespace bof3::story::internal {

void EmitDesertCompassOverlay(const DesertNavState& nav, PsxPrimEmitter* emitter);

} // namespace bof3::story::internal
