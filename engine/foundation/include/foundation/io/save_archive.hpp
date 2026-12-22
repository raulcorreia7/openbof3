#pragma once

// Portable, uncapped save archive container and slot-store seam.
// Uses schema_version = 1 with IEEE CRC-32 integrity and extensible per-archive and
// per-slot typed sections (metadata, mod data, DLC data, legacy imports, custom kinds).

#include <foundation/base/scalars.hpp>
#include <foundation/base/types.hpp>

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace foundation::io {

using namespace foundation::scalars;
using foundation::types::ByteSpan;
using foundation::types::Expected;

inline constexpr u32 kSaveArchiveSchemaVersion = 1U;
inline constexpr std::array<byte, 4> kSaveArchiveMagic = {byte{'O'}, byte{'B'}, byte{'S'}, byte{'V'}};
inline constexpr u64 kDefaultMaxSaveArchiveBytes = 256ULL * 1024ULL * 1024ULL;

enum class SaveArchiveError : u8 {
    InvalidMagic,
    UnsupportedSchema,
    Truncated,
    ChecksumMismatch,
    DuplicateSlotId,
    InvalidSection,
    SizeLimitExceeded,
};

enum class SectionKind : u16 {
    CoreMetadata = 1U,
    ModData = 2U,
    DlcData = 3U,
    LegacyImport = 4U,
    Custom = 0x8000U,
};

struct SaveSection {
    SectionKind kind = SectionKind::ModData;
    u32 schema_version = kSaveArchiveSchemaVersion;
    std::string namespace_id;
    std::vector<byte> data;
};

struct SaveSlotRecord {
    std::string id;
    std::string title;
    u32 format_version = kSaveArchiveSchemaVersion;
    u64 updated_epoch_s = 0U;
    u64 playtime_ms = 0U;
    std::vector<byte> payload;
    std::vector<SaveSection> sections;

    [[nodiscard]] const SaveSection* find_section(std::string_view ns, SectionKind kind) const noexcept;
    void upsert_section(SaveSection section);
    bool remove_section(std::string_view ns, SectionKind kind) noexcept;
};

struct SaveArchive {
    u32 schema_version = kSaveArchiveSchemaVersion;
    std::string profile_id;
    std::vector<SaveSlotRecord> slots;
    std::vector<SaveSection> archive_sections;

    [[nodiscard]] const SaveSlotRecord* find_slot(std::string_view id) const noexcept;
    [[nodiscard]] SaveSlotRecord* find_slot_mut(std::string_view id) noexcept;
    void upsert_slot(SaveSlotRecord slot);
    bool remove_slot(std::string_view id) noexcept;

    [[nodiscard]] const SaveSection* find_section(std::string_view ns, SectionKind kind) const noexcept;
    void upsert_section(SaveSection section);
    bool remove_section(std::string_view ns, SectionKind kind) noexcept;
};

struct SaveArchiveLimits {
    u64 max_archive_bytes = kDefaultMaxSaveArchiveBytes;
};

[[nodiscard]] std::string_view save_archive_error_name(SaveArchiveError err) noexcept;

[[nodiscard]] Expected<std::vector<byte>, SaveArchiveError> encode_save_archive(const SaveArchive& archive);
[[nodiscard]] Expected<SaveArchive, SaveArchiveError> decode_save_archive(ByteSpan encoded,
                                                                          SaveArchiveLimits limits = {});

// Narrow swappable persistence seam for dynamic save slots.
class ISaveSlotStore {
public:
    virtual ~ISaveSlotStore() = default;

    [[nodiscard]] virtual std::vector<std::string> list_slot_ids() const = 0;
    [[nodiscard]] virtual Expected<SaveSlotRecord, SaveArchiveError> load_slot(std::string_view id) const = 0;
    [[nodiscard]] virtual Expected<void, SaveArchiveError> save_slot(SaveSlotRecord record) = 0;
    virtual bool delete_slot(std::string_view id) = 0;
    [[nodiscard]] virtual SaveArchive export_archive() const = 0;
    [[nodiscard]] virtual Expected<void, SaveArchiveError> import_archive(const SaveArchive& archive) = 0;
};

// In-memory reference implementation with zero slot-count or payload-size caps.
class MemorySaveSlotStore final : public ISaveSlotStore {
public:
    explicit MemorySaveSlotStore(std::string profile_id = "default");

    [[nodiscard]] std::vector<std::string> list_slot_ids() const override;
    [[nodiscard]] Expected<SaveSlotRecord, SaveArchiveError> load_slot(std::string_view id) const override;
    [[nodiscard]] Expected<void, SaveArchiveError> save_slot(SaveSlotRecord record) override;
    bool delete_slot(std::string_view id) override;
    [[nodiscard]] SaveArchive export_archive() const override { return archive_; }
    [[nodiscard]] Expected<void, SaveArchiveError> import_archive(const SaveArchive& archive) override;

private:
    SaveArchive archive_;
};

} // namespace foundation::io
