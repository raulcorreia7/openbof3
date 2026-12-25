#pragma once

// [bof3:area.childhood] Source: AREA030..AREA104 (emi/area/area030..104/00 :: RegisterChildhoodAreaPrograms)
#include <bof3/story/data/area_program.hpp>

namespace bof3::story {

inline constexpr u32 kChildhoodAreaMinId = 36u;
inline constexpr u32 kChildhoodAreaMaxId = 115u;
inline constexpr usize kChildhoodAreaCount = 80u;

// Registers all 80 Childhood area handlers (area036..area115) in ProgramRegistry<AreaProgram>.
void RegisterChildhoodAreas(ProgramRegistry<AreaProgram>& registry);

} // namespace bof3::story
