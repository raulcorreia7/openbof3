#pragma once

#include <engine/sim/replay.hpp>

#include <vector>

namespace sim::replay_detail {

[[nodiscard]] std::vector<ReplaySettingEntry> CanonicalizeSettings(Span<ReplaySettingEntry> settings);
[[nodiscard]] bool HasValidTickRate(const ReplaySessionHeader& header) noexcept;
[[nodiscard]] bool EventsAreMonotonic(Span<ReplayEvent> events) noexcept;

} // namespace sim::replay_detail
