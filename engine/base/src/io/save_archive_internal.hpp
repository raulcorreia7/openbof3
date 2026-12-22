#pragma once

#include <engine/base/io/save_archive.hpp>

#include <vector>

namespace io::detail {

[[nodiscard]] Expected<void, SaveArchiveError> ValidateSlotUniqueness(const std::vector<SaveSlotRecord>& slots);

} // namespace io::detail
