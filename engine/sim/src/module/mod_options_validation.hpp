#pragma once

#include <engine/sim/mod_options.hpp>

#include <ankerl/unordered_dense.h>

namespace sim::mod_options_detail {

using RestoredMap = ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, i32>>;

[[nodiscard]] bool ValidOptionValue(const LuauOption& option, i32 value);
[[nodiscard]] LuauError OptionError(const ModOptionRow& row, StrView message);
[[nodiscard]] Expected<void, LuauError> ValidateOptionSchema(const ModOptionRow& row);
[[nodiscard]] Expected<void, LuauError> ValidatePackIds(Span<const Str> pack_ids);
[[nodiscard]] Expected<void, LuauError> CollectRestored(Span<const ModSetting> restored, RestoredMap& values);
[[nodiscard]] Expected<void, LuauError> ActivateEditable(LuauHost& host, MutSpan<ModOptionRow> rows,
                                                         const RestoredMap& restored);

} // namespace sim::mod_options_detail
