#pragma once

#include <engine/sim/mod_options.hpp>

#include <ankerl/unordered_dense.h>

namespace sim::mod_options_detail {

using RestoredMap = ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, i32>>;

[[nodiscard]] bool valid_option_value(const LuauOption& option, i32 value);
[[nodiscard]] LuauError option_error(const ModOptionRow& row, StrView message);
[[nodiscard]] Expected<void, LuauError> validate_option_schema(const ModOptionRow& row);
[[nodiscard]] Expected<void, LuauError> validate_pack_ids(Span<const Str> pack_ids);
[[nodiscard]] Expected<void, LuauError> collect_restored(Span<const ModSetting> restored, RestoredMap& values);
[[nodiscard]] Expected<void, LuauError> activate_editable(LuauHost& host, MutSpan<ModOptionRow> rows,
                                                          const RestoredMap& restored);

} // namespace sim::mod_options_detail
