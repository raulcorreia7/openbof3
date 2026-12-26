#pragma once

// Typed JSON codec serializing core::memory::ModBag namespaces into isolated
// SectionKind::ModData sections of io::SaveSlotRecord.

#include <engine/core/memory/mod_bag.hpp>
#include <engine/core/save/save_archive.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

namespace io {

// Replaces SectionKind::ModData sections in slot with one deterministic section per mod namespace.
// Leaves non-ModData sections and core slot payload untouched.
void WriteModBagToSlot(SaveSlotRecord& slot, const core::memory::ModBag& bag);

// Reads all SectionKind::ModData sections from slot back into a typed ModBag.
[[nodiscard]] core::Expected<core::memory::ModBag, core::Str> ReadModBagFromSlot(const SaveSlotRecord& slot);

} // namespace io
