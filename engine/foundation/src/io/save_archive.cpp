#include <foundation/base/bytes.hpp>
#include <foundation/base/hash.hpp>
#include <foundation/io/save_archive.hpp>

#include <algorithm>
#include <cstring>
#include <limits>
#include <unordered_set>

namespace foundation::io {
namespace {

constexpr usize kHeaderBytes = 16U;
constexpr u32 kArchiveFlagsNone = 0U;
constexpr u16 kSectionReservedNone = 0U;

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

void append_bytes(std::vector<byte>& out, ByteSpan data) {
    out.insert(out.end(), data.begin(), data.end());
}

void append_string(std::vector<byte>& out, std::string_view text) {
    foundation::base::append_le(out, static_cast<u32>(text.size()));
    const auto raw = std::as_bytes(std::span{text.data(), text.size()});
    append_bytes(out, raw);
}

Expected<void, SaveArchiveError> encode_sections(std::vector<byte>& out, const std::vector<SaveSection>& sections) {
    if (sections.size() > std::numeric_limits<u32>::max()) {
        return std::unexpected(SaveArchiveError::SizeLimitExceeded);
    }
    foundation::base::append_le(out, static_cast<u32>(sections.size()));
    for (const SaveSection& section : sections) {
        if (section.namespace_id.empty() || section.namespace_id.size() > std::numeric_limits<u32>::max()) {
            return std::unexpected(SaveArchiveError::InvalidSection);
        }
        foundation::base::append_le(out, static_cast<u16>(section.kind));
        foundation::base::append_le(out, kSectionReservedNone);
        foundation::base::append_le(out, section.schema_version);
        append_string(out, section.namespace_id);
        foundation::base::append_le(out, static_cast<u64>(section.data.size()));
        append_bytes(out, section.data);
    }
    return {};
}

Expected<void, SaveArchiveError> encode_slot(std::vector<byte>& out, const SaveSlotRecord& slot) {
    if (slot.id.empty() || slot.id.size() > std::numeric_limits<u32>::max() ||
        slot.title.size() > std::numeric_limits<u32>::max()) {
        return std::unexpected(SaveArchiveError::InvalidSection);
    }
    append_string(out, slot.id);
    append_string(out, slot.title);
    foundation::base::append_le(out, slot.format_version);
    foundation::base::append_le(out, slot.updated_epoch_s);
    foundation::base::append_le(out, slot.playtime_ms);
    foundation::base::append_le(out, static_cast<u64>(slot.payload.size()));
    append_bytes(out, slot.payload);
    return encode_sections(out, slot.sections);
}

Expected<void, SaveArchiveError> validate_slot_uniqueness(const std::vector<SaveSlotRecord>& slots) {
    std::unordered_set<std::string_view> seen;
    seen.reserve(slots.size());
    for (const SaveSlotRecord& slot : slots) {
        if (slot.id.empty()) return std::unexpected(SaveArchiveError::InvalidSection);
        if (!seen.insert(slot.id).second) return std::unexpected(SaveArchiveError::DuplicateSlotId);
    }
    return {};
}

Expected<std::string, SaveArchiveError> read_string(foundation::base::byte_reader& reader) {
    const auto len = reader.le<u32>();
    if (!len) return std::unexpected(SaveArchiveError::Truncated);
    const auto bytes = reader.take(static_cast<usize>(*len));
    if (!bytes) return std::unexpected(SaveArchiveError::Truncated);
    return std::string{reinterpret_cast<const char*>(bytes->data()), bytes->size()};
}

Expected<std::vector<byte>, SaveArchiveError> read_blob(foundation::base::byte_reader& reader) {
    const auto len = reader.le<u64>();
    if (!len || *len > static_cast<u64>(std::numeric_limits<usize>::max())) {
        return std::unexpected(SaveArchiveError::Truncated);
    }
    const auto bytes = reader.take(static_cast<usize>(*len));
    if (!bytes) return std::unexpected(SaveArchiveError::Truncated);
    return std::vector<byte>{bytes->begin(), bytes->end()};
}

Expected<std::vector<SaveSection>, SaveArchiveError> read_sections(foundation::base::byte_reader& reader) {
    const auto count = reader.le<u32>();
    if (!count) return std::unexpected(SaveArchiveError::Truncated);
    std::vector<SaveSection> sections;
    sections.reserve(std::min<usize>(static_cast<usize>(*count), 64U));
    for (u32 i = 0; i < *count; ++i) {
        const auto kind = reader.le<u16>();
        const auto reserved = reader.le<u16>();
        const auto schema = reader.le<u32>();
        if (!kind || !reserved || !schema) return std::unexpected(SaveArchiveError::Truncated);
        auto ns = read_string(reader);
        if (!ns) return std::unexpected(ns.error());
        if (ns->empty()) return std::unexpected(SaveArchiveError::InvalidSection);
        auto data = read_blob(reader);
        if (!data) return std::unexpected(data.error());
        sections.push_back(SaveSection{
            .kind = static_cast<SectionKind>(*kind),
            .schema_version = *schema,
            .namespace_id = std::move(*ns),
            .data = std::move(*data),
        });
    }
    return sections;
}

Expected<SaveSlotRecord, SaveArchiveError> read_slot(foundation::base::byte_reader& reader) {
    auto id = read_string(reader);
    if (!id) return std::unexpected(id.error());
    if (id->empty()) return std::unexpected(SaveArchiveError::InvalidSection);
    auto title = read_string(reader);
    if (!title) return std::unexpected(title.error());
    const auto format_version = reader.le<u32>();
    const auto updated_epoch_s = reader.le<u64>();
    const auto playtime_ms = reader.le<u64>();
    if (!format_version || !updated_epoch_s || !playtime_ms) return std::unexpected(SaveArchiveError::Truncated);
    auto payload = read_blob(reader);
    if (!payload) return std::unexpected(payload.error());
    auto sections = read_sections(reader);
    if (!sections) return std::unexpected(sections.error());
    return SaveSlotRecord{
        .id = std::move(*id),
        .title = std::move(*title),
        .format_version = *format_version,
        .updated_epoch_s = *updated_epoch_s,
        .playtime_ms = *playtime_ms,
        .payload = std::move(*payload),
        .sections = std::move(*sections),
    };
}

} // namespace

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
    case SaveArchiveError::DuplicateSlotId:
        return "DuplicateSlotId";
    case SaveArchiveError::InvalidSection:
        return "InvalidSection";
    case SaveArchiveError::SizeLimitExceeded:
        return "SizeLimitExceeded";
    }
    return "Unknown";
}

Expected<std::vector<byte>, SaveArchiveError> encode_save_archive(const SaveArchive& archive) {
    if (archive.schema_version != kSaveArchiveSchemaVersion) {
        return std::unexpected(SaveArchiveError::UnsupportedSchema);
    }
    if (archive.profile_id.size() > std::numeric_limits<u32>::max() ||
        archive.slots.size() > std::numeric_limits<u32>::max()) {
        return std::unexpected(SaveArchiveError::SizeLimitExceeded);
    }
    if (const auto valid = validate_slot_uniqueness(archive.slots); !valid) {
        return std::unexpected(valid.error());
    }

    std::vector<byte> body;
    append_string(body, archive.profile_id);
    if (const auto res = encode_sections(body, archive.archive_sections); !res) {
        return std::unexpected(res.error());
    }
    foundation::base::append_le(body, static_cast<u32>(archive.slots.size()));
    for (const SaveSlotRecord& slot : archive.slots) {
        if (const auto res = encode_slot(body, slot); !res) {
            return std::unexpected(res.error());
        }
    }

    std::vector<byte> out;
    out.reserve(kHeaderBytes + body.size());
    append_bytes(out, kSaveArchiveMagic);
    foundation::base::append_le(out, archive.schema_version);
    foundation::base::append_le(out, kArchiveFlagsNone);
    foundation::base::append_le(out, foundation::base::crc32(ByteSpan{body}));
    append_bytes(out, body);
    return out;
}

Expected<ByteSpan, SaveArchiveError> parse_archive_header(ByteSpan encoded, SaveArchiveLimits limits, u32& schema_out) {
    if (static_cast<u64>(encoded.size()) > limits.max_archive_bytes) {
        return std::unexpected(SaveArchiveError::SizeLimitExceeded);
    }
    if (encoded.size() < kHeaderBytes) return std::unexpected(SaveArchiveError::Truncated);
    if (std::memcmp(encoded.data(), kSaveArchiveMagic.data(), kSaveArchiveMagic.size()) != 0) {
        return std::unexpected(SaveArchiveError::InvalidMagic);
    }
    foundation::base::byte_reader header{encoded.first(kHeaderBytes)};
    (void)header.take(kSaveArchiveMagic.size());
    const auto schema = header.le<u32>();
    const auto flags = header.le<u32>();
    const auto expected_crc = header.le<u32>();
    if (!schema || !flags || !expected_crc) return std::unexpected(SaveArchiveError::Truncated);
    if (*schema != kSaveArchiveSchemaVersion) return std::unexpected(SaveArchiveError::UnsupportedSchema);
    const ByteSpan body = encoded.subspan(kHeaderBytes);
    if (foundation::base::crc32(body) != *expected_crc) {
        return std::unexpected(SaveArchiveError::ChecksumMismatch);
    }
    schema_out = *schema;
    return body;
}

Expected<SaveArchive, SaveArchiveError> decode_save_archive(ByteSpan encoded, SaveArchiveLimits limits) {
    u32 schema = 0U;
    const auto body = parse_archive_header(encoded, limits, schema);
    if (!body) return std::unexpected(body.error());

    foundation::base::byte_reader reader{*body};
    auto profile_id = read_string(reader);
    if (!profile_id) return std::unexpected(profile_id.error());
    auto archive_sections = read_sections(reader);
    if (!archive_sections) return std::unexpected(archive_sections.error());
    const auto slot_count = reader.le<u32>();
    if (!slot_count) return std::unexpected(SaveArchiveError::Truncated);

    SaveArchive archive{
        .schema_version = schema,
        .profile_id = std::move(*profile_id),
        .slots = {},
        .archive_sections = std::move(*archive_sections),
    };
    archive.slots.reserve(std::min<usize>(static_cast<usize>(*slot_count), 64U));
    for (u32 i = 0; i < *slot_count; ++i) {
        auto slot = read_slot(reader);
        if (!slot) return std::unexpected(slot.error());
        archive.slots.push_back(std::move(*slot));
    }
    if (reader.remaining() != 0U) return std::unexpected(SaveArchiveError::Truncated);
    if (const auto valid = validate_slot_uniqueness(archive.slots); !valid) {
        return std::unexpected(valid.error());
    }
    return archive;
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
    if (const auto valid = validate_slot_uniqueness(archive.slots); !valid) {
        return std::unexpected(valid.error());
    }
    archive_ = archive;
    return {};
}

} // namespace foundation::io
