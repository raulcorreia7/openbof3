#pragma once

#include <engine/base/io/save_archive.hpp>

#include <vector>

namespace io::detail {

[[nodiscard]] Expected<void, SaveArchiveError> validate_slot_uniqueness(const std::vector<SaveSlotRecord>& slots);

} // namespace io::detail
