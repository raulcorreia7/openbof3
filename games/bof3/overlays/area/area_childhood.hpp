#pragma once

#include <bof3/overlays/area/area_program.hpp>

namespace bof3::overlays {

inline constexpr u32 kChildhoodAreaMinId = 36u;
inline constexpr u32 kChildhoodAreaMaxId = 115u;
inline constexpr usize kChildhoodAreaCount = 80u;

// Registers all 80 Childhood area handlers (area036..area115) in ProgramRegistry<AreaProgram>.
void RegisterChildhoodAreas(ProgramRegistry<AreaProgram>& registry);

} // namespace bof3::overlays
