#pragma once

// Retail PS1 script/scenario lowerer (RW-10): translates retail disc script tables
// and scenario bytecode strictly inside games/bof3/legacy/ into native bof3::ScenarioScript IR
// and valid strict Luau source. ZERO retail opcodes exist in games/bof3/libbof3_game.so.

#include <bof3/scenario_dialogue_menus.hpp>
#include <engine/core/types.hpp>

#include <cstddef>

namespace bof3::legacy {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

struct LoweredRetailScript {
    Str script_id;
    ScenarioScript ir;
    Str luau_source;
    usize section_count = 0;
    usize record_count = 0;
};

// Parses a retail ScriptTable payload (content::retail::parse_script) and lowers it to ScenarioScript IR + Luau.
[[nodiscard]] Expected<LoweredRetailScript, Str> lower_retail_script_table(StrView script_id,
                                                                           Span<const std::byte> bytes);

// Lowers a retail scenario/event bytecode blob into native ScenarioScript IR + strict Luau source.
[[nodiscard]] LoweredRetailScript lower_retail_scenario_blob(StrView script_id, Span<const std::byte> bytes);

} // namespace bof3::legacy
