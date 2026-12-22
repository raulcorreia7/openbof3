#include <engine/base/bytes.hpp>
#include <engine/base/hash.hpp>

#include "save_archive_internal.hpp"

#include <algorithm>
#include <cstring>
#include <limits>

namespace io {
namespace {

constexpr usize kHeaderBytes = 16U;
constexpr u32 kArchiveFlagsNone = 0U;
constexpr u16 kSectionReservedNone = 0U;
constexpr usize kInitialReserveCap = 64U;

void AppendBytes(std::vector<byte>& out, ByteSpan data) {
    out.insert(out.end(), data.begin(), data.end());
}

void AppendString(std::vector<byte>& out, std::string_view text) {
    core::AppendLe(out, static_cast<u32>(text.size()));
    const auto raw = std::as_bytes(std::span{text.data(), text.size()});
    AppendBytes(out, raw);
}

Expected<void, SaveArchiveError> EncodeSections(std::vector<byte>& out, const std::vector<SaveSection>& sections) {
    if (sections.size() > std::numeric_limits<u32>::max()) {
        return std::unexpected(SaveArchiveError::SizeLimitExceeded);
    }
    core::AppendLe(out, static_cast<u32>(sections.size()));
    for (const SaveSection& section : sections) {
        if (section.namespace_id.empty() || section.namespace_id.size() > std::numeric_limits<u32>::max()) {
            return std::unexpected(SaveArchiveError::InvalidSection);
        }
        core::AppendLe(out, static_cast<u16>(section.kind));
        core::AppendLe(out, kSectionReservedNone);
        core::AppendLe(out, section.schema_version);
        AppendString(out, section.namespace_id);
        core::AppendLe(out, static_cast<u64>(section.data.size()));
        AppendBytes(out, section.data);
    }
    return {};
}

Expected<void, SaveArchiveError> EncodeSlot(std::vector<byte>& out, const SaveSlotRecord& slot) {
    if (slot.id.empty() || slot.id.size() > std::numeric_limits<u32>::max() ||
        slot.title.size() > std::numeric_limits<u32>::max()) {
        return std::unexpected(SaveArchiveError::InvalidSection);
    }
    AppendString(out, slot.id);
    AppendString(out, slot.title);
    core::AppendLe(out, slot.format_version);
    core::AppendLe(out, slot.updated_epoch_s);
    core::AppendLe(out, slot.playtime_ms);
    core::AppendLe(out, static_cast<u64>(slot.payload.size()));
    AppendBytes(out, slot.payload);
    return EncodeSections(out, slot.sections);
}

Expected<std::string, SaveArchiveError> ReadString(core::ByteReader& reader) {
    const auto len = reader.Le<u32>();
    if (!len) return std::unexpected(SaveArchiveError::Truncated);
    const auto bytes = reader.Take(static_cast<usize>(*len));
    if (!bytes) return std::unexpected(SaveArchiveError::Truncated);
    return std::string{reinterpret_cast<const char*>(bytes->data()), bytes->size()};
}

Expected<std::vector<byte>, SaveArchiveError> ReadBlob(core::ByteReader& reader) {
    const auto len = reader.Le<u64>();
    if (!len || *len > static_cast<u64>(std::numeric_limits<usize>::max())) {
        return std::unexpected(SaveArchiveError::Truncated);
    }
    const auto bytes = reader.Take(static_cast<usize>(*len));
    if (!bytes) return std::unexpected(SaveArchiveError::Truncated);
    return std::vector<byte>{bytes->begin(), bytes->end()};
}

Expected<std::vector<SaveSection>, SaveArchiveError> ReadSections(core::ByteReader& reader) {
    const auto count = reader.Le<u32>();
    if (!count) return std::unexpected(SaveArchiveError::Truncated);
    std::vector<SaveSection> sections;
    sections.reserve(std::min<usize>(static_cast<usize>(*count), kInitialReserveCap));
    for (u32 i = 0; i < *count; ++i) {
        const auto kind = reader.Le<u16>();
        const auto reserved = reader.Le<u16>();
        const auto schema = reader.Le<u32>();
        if (!kind || !reserved || !schema) return std::unexpected(SaveArchiveError::Truncated);
        auto ns = ReadString(reader);
        if (!ns) return std::unexpected(ns.error());
        if (ns->empty()) return std::unexpected(SaveArchiveError::InvalidSection);
        auto data = ReadBlob(reader);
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

Expected<SaveSlotRecord, SaveArchiveError> ReadSlot(core::ByteReader& reader) {
    auto id = ReadString(reader);
    if (!id) return std::unexpected(id.error());
    if (id->empty()) return std::unexpected(SaveArchiveError::InvalidSection);
    auto title = ReadString(reader);
    if (!title) return std::unexpected(title.error());
    const auto format_version = reader.Le<u32>();
    const auto updated_epoch_s = reader.Le<u64>();
    const auto playtime_ms = reader.Le<u64>();
    if (!format_version || !updated_epoch_s || !playtime_ms) return std::unexpected(SaveArchiveError::Truncated);
    auto payload = ReadBlob(reader);
    if (!payload) return std::unexpected(payload.error());
    auto sections = ReadSections(reader);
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

Expected<ByteSpan, SaveArchiveError> ParseArchiveHeader(ByteSpan encoded, SaveArchiveLimits limits, u32& schema_out) {
    if (static_cast<u64>(encoded.size()) > limits.max_archive_bytes) {
        return std::unexpected(SaveArchiveError::SizeLimitExceeded);
    }
    if (encoded.size() < kHeaderBytes) return std::unexpected(SaveArchiveError::Truncated);
    if (std::memcmp(encoded.data(), kSaveArchiveMagic.data(), kSaveArchiveMagic.size()) != 0) {
        return std::unexpected(SaveArchiveError::InvalidMagic);
    }
    core::ByteReader header{encoded.first(kHeaderBytes)};
    (void)header.Take(kSaveArchiveMagic.size());
    const auto schema = header.Le<u32>();
    const auto flags = header.Le<u32>();
    const auto expected_crc = header.Le<u32>();
    if (!schema || !flags || !expected_crc) return std::unexpected(SaveArchiveError::Truncated);
    if (*schema != kSaveArchiveSchemaVersion) return std::unexpected(SaveArchiveError::UnsupportedSchema);
    const ByteSpan body = encoded.subspan(kHeaderBytes);
    if (core::Crc32(body) != *expected_crc) {
        return std::unexpected(SaveArchiveError::ChecksumMismatch);
    }
    schema_out = *schema;
    return body;
}

} // namespace

Expected<std::vector<byte>, SaveArchiveError> EncodeSaveArchive(const SaveArchive& archive) {
    if (archive.schema_version != kSaveArchiveSchemaVersion) {
        return std::unexpected(SaveArchiveError::UnsupportedSchema);
    }
    if (archive.profile_id.size() > std::numeric_limits<u32>::max() ||
        archive.slots.size() > std::numeric_limits<u32>::max()) {
        return std::unexpected(SaveArchiveError::SizeLimitExceeded);
    }
    if (const auto valid = detail::ValidateSlotUniqueness(archive.slots); !valid) {
        return std::unexpected(valid.error());
    }

    std::vector<byte> body;
    AppendString(body, archive.profile_id);
    if (const auto res = EncodeSections(body, archive.archive_sections); !res) {
        return std::unexpected(res.error());
    }
    core::AppendLe(body, static_cast<u32>(archive.slots.size()));
    for (const SaveSlotRecord& slot : archive.slots) {
        if (const auto res = EncodeSlot(body, slot); !res) {
            return std::unexpected(res.error());
        }
    }

    std::vector<byte> out;
    out.reserve(kHeaderBytes + body.size());
    AppendBytes(out, kSaveArchiveMagic);
    core::AppendLe(out, archive.schema_version);
    core::AppendLe(out, kArchiveFlagsNone);
    core::AppendLe(out, core::Crc32(ByteSpan{body}));
    AppendBytes(out, body);
    return out;
}

Expected<SaveArchive, SaveArchiveError> DecodeSaveArchive(ByteSpan encoded, SaveArchiveLimits limits) {
    u32 schema = 0U;
    const auto body = ParseArchiveHeader(encoded, limits, schema);
    if (!body) return std::unexpected(body.error());

    core::ByteReader reader{*body};
    auto profile_id = ReadString(reader);
    if (!profile_id) return std::unexpected(profile_id.error());
    auto archive_sections = ReadSections(reader);
    if (!archive_sections) return std::unexpected(archive_sections.error());
    const auto slot_count = reader.Le<u32>();
    if (!slot_count) return std::unexpected(SaveArchiveError::Truncated);

    SaveArchive archive{
        .schema_version = schema,
        .profile_id = std::move(*profile_id),
        .slots = {},
        .archive_sections = std::move(*archive_sections),
    };
    archive.slots.reserve(std::min<usize>(static_cast<usize>(*slot_count), kInitialReserveCap));
    for (u32 i = 0; i < *slot_count; ++i) {
        auto slot = ReadSlot(reader);
        if (!slot) return std::unexpected(slot.error());
        archive.slots.push_back(std::move(*slot));
    }
    if (reader.Remaining() != 0U) return std::unexpected(SaveArchiveError::Truncated);
    if (const auto valid = detail::ValidateSlotUniqueness(archive.slots); !valid) {
        return std::unexpected(valid.error());
    }
    return archive;
}

} // namespace io
