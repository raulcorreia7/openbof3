#pragma once

#include <engine/sim/replay.hpp>

#include <vector>

namespace sim::replay_detail {

[[nodiscard]] std::vector<ReplaySettingEntry> canonicalize_settings(Span<ReplaySettingEntry> settings);
[[nodiscard]] bool has_valid_tick_rate(const ReplaySessionHeader& header) noexcept;
[[nodiscard]] bool events_are_monotonic(Span<ReplayEvent> events) noexcept;

} // namespace sim::replay_detail
