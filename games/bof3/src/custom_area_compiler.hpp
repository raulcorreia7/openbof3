#pragma once

#include <bof3/content.hpp>
#include <openbof3/modding/custom_area.hpp>

#include <vector>

namespace bof3 {

// Compiles a validated CustomAreaSpec into a playable FieldMap, reusing retail disc
// tile atlases, vertical cliff wall textures, and authentic NPC/chest/character sprites.
[[nodiscard]] FieldMap compile_custom_area(const openbof3::sdk::modding::CustomAreaSpec& spec,
                                           const GameContent& content);

// Extracts and compiles all mod-defined custom areas from a Stage-1 PrototypeDb.
[[nodiscard]] Expected<std::vector<FieldMap>, Str> compile_custom_areas(const engine::sim::PrototypeDb& db,
                                                                        const GameContent& content);

} // namespace bof3
