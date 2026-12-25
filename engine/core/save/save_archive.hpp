#pragma once

// Portable, uncapped save archive container and slot-store seam.
// Uses schema_version = 1 with IEEE CRC-32 integrity and extensible per-archive and
// per-slot typed sections (metadata, mod data, DLC data, classic imports, custom kinds).

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace io {

using core::byte;
using core::ByteSpan;
using core::Expected;
using core::u16;
using core::u32;
using core::u64;
using core::u8;

inline constexpr u32 kSaveArchiveSchemaVersion = 1U;
inline constexpr std::array<byte, 4> kSaveArchiveMagic = {byte{'O'}, byte{'B'}, byte{'S'}, byte{'V'}};
inline constexpr u64 kDefaultMaxSaveArchiveBytes = 256ULL * 1024ULL * 1024ULL;

enum class SaveArchiveError : u8 {
    InvalidMagic,
    UnsupportedSchema,
    Truncated,
    ChecksumMismatch,
    DuplicateSlotID,
    InvalidSection,
    SizeLimitExceeded,
};

enum class SectionKind : u16 {
    CoreMetadata = 1U,
    ModData = 2U,
    DlcData = 3U,
    ClassicImport = 4U,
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

    [[nodiscard]] const SaveSection* FindSection(std::string_view ns, SectionKind kind) const noexcept;
    void UpsertSection(SaveSection section);
    bool RemoveSection(std::string_view ns, SectionKind kind) noexcept;
};

struct SaveArchive {
    u32 schema_version = kSaveArchiveSchemaVersion;
    std::string profile_id;
    std::vector<SaveSlotRecord> slots;
    std::vector<SaveSection> archive_sections;

    [[nodiscard]] const SaveSlotRecord* FindSlot(std::string_view id) const noexcept;
    [[nodiscard]] SaveSlotRecord* FindSlotMut(std::string_view id) noexcept;
    void UpsertSlot(SaveSlotRecord slot);
    bool RemoveSlot(std::string_view id) noexcept;

    [[nodiscard]] const SaveSection* FindSection(std::string_view ns, SectionKind kind) const noexcept;
    void UpsertSection(SaveSection section);
    bool RemoveSection(std::string_view ns, SectionKind kind) noexcept;
};

struct SaveArchiveLimits {
    u64 max_archive_bytes = kDefaultMaxSaveArchiveBytes;
};

[[nodiscard]] std::string_view SaveArchiveErrorName(SaveArchiveError err) noexcept;

[[nodiscard]] Expected<std::vector<byte>, SaveArchiveError> EncodeSaveArchive(const SaveArchive& archive);
[[nodiscard]] Expected<SaveArchive, SaveArchiveError> DecodeSaveArchive(ByteSpan encoded,
                                                                        SaveArchiveLimits limits = {});

// Narrow swappable persistence seam for dynamic save slots.
class ISaveSlotStore {
public:
    virtual ~ISaveSlotStore() = default;

    [[nodiscard]] virtual std::vector<std::string> ListSlotIds() const = 0;
    [[nodiscard]] virtual Expected<SaveSlotRecord, SaveArchiveError> LoadSlot(std::string_view id) const = 0;
    [[nodiscard]] virtual Expected<void, SaveArchiveError> SaveSlot(SaveSlotRecord record) = 0;
    virtual bool DeleteSlot(std::string_view id) = 0;
    [[nodiscard]] virtual SaveArchive ExportArchive() const = 0;
    [[nodiscard]] virtual Expected<void, SaveArchiveError> ImportArchive(const SaveArchive& archive) = 0;
};

// In-memory reference implementation with zero slot-count or payload-size caps.
class MemorySaveSlotStore final : public ISaveSlotStore {
public:
    explicit MemorySaveSlotStore(std::string profile_id = "default");

    [[nodiscard]] std::vector<std::string> ListSlotIds() const override;
    [[nodiscard]] Expected<SaveSlotRecord, SaveArchiveError> LoadSlot(std::string_view id) const override;
    [[nodiscard]] Expected<void, SaveArchiveError> SaveSlot(SaveSlotRecord record) override;
    bool DeleteSlot(std::string_view id) override;
    [[nodiscard]] SaveArchive ExportArchive() const override { return m_archive; }
    [[nodiscard]] Expected<void, SaveArchiveError> ImportArchive(const SaveArchive& archive) override;

private:
    SaveArchive m_archive;
};

} // namespace io
