#include "archive_internal.hpp"

#include <algorithm>

namespace io {
namespace {

const SaveSection* FindSectionImpl(const std::vector<SaveSection>& sections, std::string_view ns,
                                   SectionKind kind) noexcept {
    const auto it = std::ranges::find_if(
        sections, [&](const SaveSection& entry) { return entry.kind == kind && entry.namespace_id == ns; });
    return it != sections.end() ? &(*it) : nullptr;
}

void UpsertSectionImpl(std::vector<SaveSection>& sections, SaveSection section) {
    const auto it = std::ranges::find_if(sections, [&](const SaveSection& entry) {
        return entry.kind == section.kind && entry.namespace_id == section.namespace_id;
    });
    if (it != sections.end()) {
        *it = std::move(section);
        return;
    }
    sections.push_back(std::move(section));
}

bool RemoveSectionImpl(std::vector<SaveSection>& sections, std::string_view ns, SectionKind kind) noexcept {
    const auto it = std::ranges::find_if(
        sections, [&](const SaveSection& entry) { return entry.kind == kind && entry.namespace_id == ns; });
    if (it == sections.end()) return false;
    sections.erase(it);
    return true;
}

} // namespace

} // namespace io

namespace io::detail {

Expected<void, SaveArchiveError> ValidateSlotUniqueness(const std::vector<SaveSlotRecord>& slots) {
    std::vector<std::string_view> seen;
    seen.reserve(slots.size());
    for (const SaveSlotRecord& slot : slots) {
        if (slot.id.empty()) return std::unexpected(SaveArchiveError::InvalidSection);
        const auto pos = std::ranges::lower_bound(seen, slot.id);
        if (pos != seen.end() && *pos == slot.id) return std::unexpected(SaveArchiveError::DuplicateSlotID);
        seen.insert(pos, slot.id);
    }
    return {};
}

} // namespace io::detail

namespace io {

const SaveSection* SaveSlotRecord::FindSection(std::string_view ns, SectionKind kind) const noexcept {
    return FindSectionImpl(sections, ns, kind);
}

void SaveSlotRecord::UpsertSection(SaveSection section) {
    UpsertSectionImpl(sections, std::move(section));
}

bool SaveSlotRecord::RemoveSection(std::string_view ns, SectionKind kind) noexcept {
    return RemoveSectionImpl(sections, ns, kind);
}

const SaveSlotRecord* SaveArchive::FindSlot(std::string_view id) const noexcept {
    const auto it = std::ranges::find_if(slots, [&](const SaveSlotRecord& slot) { return slot.id == id; });
    return it != slots.end() ? &(*it) : nullptr;
}

SaveSlotRecord* SaveArchive::FindSlotMut(std::string_view id) noexcept {
    const auto it = std::ranges::find_if(slots, [&](const SaveSlotRecord& slot) { return slot.id == id; });
    return it != slots.end() ? &(*it) : nullptr;
}

void SaveArchive::UpsertSlot(SaveSlotRecord slot) {
    if (SaveSlotRecord* existing = FindSlotMut(slot.id); existing != nullptr) {
        *existing = std::move(slot);
        return;
    }
    slots.push_back(std::move(slot));
}

bool SaveArchive::RemoveSlot(std::string_view id) noexcept {
    const auto it = std::ranges::find_if(slots, [&](const SaveSlotRecord& slot) { return slot.id == id; });
    if (it == slots.end()) return false;
    slots.erase(it);
    return true;
}

const SaveSection* SaveArchive::FindSection(std::string_view ns, SectionKind kind) const noexcept {
    return FindSectionImpl(archive_sections, ns, kind);
}

void SaveArchive::UpsertSection(SaveSection section) {
    UpsertSectionImpl(archive_sections, std::move(section));
}

bool SaveArchive::RemoveSection(std::string_view ns, SectionKind kind) noexcept {
    return RemoveSectionImpl(archive_sections, ns, kind);
}

std::string_view SaveArchiveErrorName(SaveArchiveError err) noexcept {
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
    m_archive.profile_id = std::move(profile_id);
}

std::vector<std::string> MemorySaveSlotStore::ListSlotIds() const {
    std::vector<std::string> ids;
    ids.reserve(m_archive.slots.size());
    for (const SaveSlotRecord& slot : m_archive.slots) {
        ids.push_back(slot.id);
    }
    return ids;
}

Expected<SaveSlotRecord, SaveArchiveError> MemorySaveSlotStore::LoadSlot(std::string_view id) const {
    const SaveSlotRecord* slot = m_archive.FindSlot(id);
    if (slot == nullptr) return std::unexpected(SaveArchiveError::InvalidSection);
    return *slot;
}

Expected<void, SaveArchiveError> MemorySaveSlotStore::SaveSlot(SaveSlotRecord record) {
    if (record.id.empty()) return std::unexpected(SaveArchiveError::InvalidSection);
    m_archive.UpsertSlot(std::move(record));
    return {};
}

bool MemorySaveSlotStore::DeleteSlot(std::string_view id) {
    return m_archive.RemoveSlot(id);
}

Expected<void, SaveArchiveError> MemorySaveSlotStore::ImportArchive(const SaveArchive& archive) {
    if (archive.schema_version != kSaveArchiveSchemaVersion) {
        return std::unexpected(SaveArchiveError::UnsupportedSchema);
    }
    if (const auto valid = detail::ValidateSlotUniqueness(archive.slots); !valid) {
        return std::unexpected(valid.error());
    }
    m_archive = archive;
    return {};
}

} // namespace io
