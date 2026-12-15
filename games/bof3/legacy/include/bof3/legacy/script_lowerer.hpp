#pragma once

// Decode USA field dialogue and extract the supported calls from scenario overlays.
// Neither the host nor the game executes instructions from the disc.

#include <bof3/scenario_dialogue_menus.hpp>
#include <engine/core/types.hpp>

#include <cstddef>

namespace content::retail {
struct EmiArchive;
}

namespace bof3::legacy {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

[[nodiscard]] std::vector<Str> decode_field_messages(const content::retail::EmiArchive& archive,
                                                     std::vector<std::vector<Str>>* choices = nullptr);
[[nodiscard]] Opt<usize> resolve_field_message(ByteSpan overlay, usize script_table_offset, u16 ref,
                                               Span<const u16> set_conditions = {});

struct LoweredRetailScript {
    Str script_id;
    ScenarioScript ir;
    Str luau_source;
    usize section_count = 0;
    usize record_count = 0;
};

// Animation tables provide timing data, separate from the event overlays.
[[nodiscard]] Expected<LoweredRetailScript, Str> lower_retail_script_table(StrView script_id,
                                                                           Span<const std::byte> bytes);

// Extracts immediate local message calls in code order. Dynamic calls and branches are omitted.
[[nodiscard]] LoweredRetailScript lower_retail_scenario_blob(StrView script_id, Span<const std::byte> bytes);

} // namespace bof3::legacy
