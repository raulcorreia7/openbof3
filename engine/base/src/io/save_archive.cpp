#include "save_archive_internal.hpp"

#include <algorithm>
#include <unordered_set>

namespace io {
namespace {

const SaveSection* find_section_impl(const std::vector<SaveSection>& sections, std::string_view ns,
                                     SectionKind kind) noexcept {
    const auto it = std::ranges::find_if(
        sections, [&](const SaveSection& entry) { return entry.kind == kind && entry.namespace_id == ns; });
    return it != sections.end() ? &(*it) : nullptr;
}

void upsert_section_impl(std::vector<SaveSection>& sections, SaveSection section) {
    const auto it = std::ranges::find_if(sections, [&](const SaveSection& entry) {
        return entry.kind == section.kind && entry.namespace_id == section.namespace_id;
    });
    if (it != sections.end()) {
        *it = std::move(section);
        return;
    }
    sections.push_back(std::move(section));
}

bool remove_section_impl(std::vector<SaveSection>& sections, std::string_view ns, SectionKind kind) noexcept {
    const auto it = std::ranges::find_if(
        sections, [&](const SaveSection& entry) { return entry.kind == kind && entry.namespace_id == ns; });
    if (it == sections.end()) return false;
    sections.erase(it);
    return true;
}

} // namespace

namespace detail {

Expected<void, SaveArchiveError> validate_slot_uniqueness(const std::vector<SaveSlotRecord>& slots) {
    std::unordered_set<std::string_view> seen;
    seen.reserve(slots.size());
    for (const SaveSlotRecord& slot : slots) {
        if (slot.id.empty()) return std::unexpected(SaveArchiveError::InvalidSection);
        if (!seen.insert(slot.id).second) return std::unexpected(SaveArchiveError::DuplicateSlotID);
    }
    return {};
}

} // namespace detail

const SaveSection* SaveSlotRecord::find_section(std::string_view ns, SectionKind kind) const noexcept {
    return find_section_impl(sections, ns, kind);
}

void SaveSlotRecord::upsert_section(SaveSection section) {
    upsert_section_impl(sections, std::move(section));
}

bool SaveSlotRecord::remove_section(std::string_view ns, SectionKind kind) noexcept {
    return remove_section_impl(sections, ns, kind);
}

const SaveSlotRecord* SaveArchive::find_slot(std::string_view id) const noexcept {
    const auto it = std::ranges::find_if(slots, [&](const SaveSlotRecord& slot) { return slot.id == id; });
    return it != slots.end() ? &(*it) : nullptr;
}

SaveSlotRecord* SaveArchive::find_slot_mut(std::string_view id) noexcept {
    const auto it = std::ranges::find_if(slots, [&](const SaveSlotRecord& slot) { return slot.id == id; });
    return it != slots.end() ? &(*it) : nullptr;
}

void SaveArchive::upsert_slot(SaveSlotRecord slot) {
    if (SaveSlotRecord* existing = find_slot_mut(slot.id); existing != nullptr) {
        *existing = std::move(slot);
        return;
    }
    slots.push_back(std::move(slot));
}

bool SaveArchive::remove_slot(std::string_view id) noexcept {
    const auto it = std::ranges::find_if(slots, [&](const SaveSlotRecord& slot) { return slot.id == id; });
    if (it == slots.end()) return false;
    slots.erase(it);
    return true;
}

const SaveSection* SaveArchive::find_section(std::string_view ns, SectionKind kind) const noexcept {
    return find_section_impl(archive_sections, ns, kind);
}

void SaveArchive::upsert_section(SaveSection section) {
    upsert_section_impl(archive_sections, std::move(section));
}

bool SaveArchive::remove_section(std::string_view ns, SectionKind kind) noexcept {
    return remove_section_impl(archive_sections, ns, kind);
}

std::string_view save_archive_error_name(SaveArchiveError err) noexcept {
    switch (err) {
    case SaveArchiveError::InvalidMagic:
        return "InvalidMagic";
    case SaveArchiveError::UnsupportedSchema:
        return "UnsupportedSchema";
    case SaveArchiveError::Truncated:
        return "Truncated";
    case SaveArchiveError::ChecksumMismatch:
        return "ChecksumMismatch";
    case SaveArchiveError::DuplicateSlotID:
        return "DuplicateSlotID";
    case SaveArchiveError::InvalidSection:
        return "InvalidSection";
    case SaveArchiveError::SizeLimitExceeded:
        return "SizeLimitExceeded";
    }
    return "Unknown";
}

MemorySaveSlotStore::MemorySaveSlotStore(std::string profile_id) {
    archive_.profile_id = std::move(profile_id);
}

std::vector<std::string> MemorySaveSlotStore::list_slot_ids() const {
    std::vector<std::string> ids;
    ids.reserve(archive_.slots.size());
    for (const SaveSlotRecord& slot : archive_.slots) {
        ids.push_back(slot.id);
    }
    return ids;
}

Expected<SaveSlotRecord, SaveArchiveError> MemorySaveSlotStore::load_slot(std::string_view id) const {
    const SaveSlotRecord* slot = archive_.find_slot(id);
    if (slot == nullptr) return std::unexpected(SaveArchiveError::InvalidSection);
    return *slot;
}

Expected<void, SaveArchiveError> MemorySaveSlotStore::save_slot(SaveSlotRecord record) {
    if (record.id.empty()) return std::unexpected(SaveArchiveError::InvalidSection);
    archive_.upsert_slot(std::move(record));
    return {};
}

bool MemorySaveSlotStore::delete_slot(std::string_view id) {
    return archive_.remove_slot(id);
}

Expected<void, SaveArchiveError> MemorySaveSlotStore::import_archive(const SaveArchive& archive) {
    if (archive.schema_version != kSaveArchiveSchemaVersion) {
        return std::unexpected(SaveArchiveError::UnsupportedSchema);
    }
    if (const auto valid = detail::validate_slot_uniqueness(archive.slots); !valid) {
        return std::unexpected(valid.error());
    }
    archive_ = archive;
    return {};
}

} // namespace io
