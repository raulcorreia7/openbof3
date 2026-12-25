#pragma once

// [bof3:area.childhood] Clean-room childhood area program registration (AREA030..AREA104).
#include <bof3/story/data/area_program.hpp>

namespace bof3::story {

inline constexpr u32 kChildhoodAreaMinId = 36u;
inline constexpr u32 kChildhoodAreaMaxId = 115u;
inline constexpr usize kChildhoodAreaCount = 80u;

// Registers all 80 Childhood area handlers (area036..area115) in ProgramRegistry<AreaProgram>.
void RegisterChildhoodAreas(ProgramRegistry<AreaProgram>& registry);

} // namespace bof3::story
