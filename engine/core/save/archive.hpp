#pragma once

// Portable, uncapped save archive container and slot-store seam.
// Uses schema_version = 1 with IEEE CRC-32 integrity and extensible per-archive and
// per-slot typed sections (metadata, mod data, DLC data, classic imports, custom kinds).

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <limits>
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
inline constexpr u64 kDefaultMaxSaveArchiveBytes = std::numeric_limits<u64>::max();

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
    core::Str namespace_id;
    std::vector<byte> data;
};

struct SaveSlotRecord {
    core::Str id;
    core::Str title;
    u32 format_version = kSaveArchiveSchemaVersion;
    u64 updated_epoch_s = 0U;
    u64 playtime_ms = 0U;
    std::vector<byte> payload;
    std::vector<SaveSection> sections;

    [[nodiscard]] const SaveSection* FindSection(core::StrView ns, SectionKind kind) const noexcept;
    void UpsertSection(SaveSection section);
    bool RemoveSection(core::StrView ns, SectionKind kind) noexcept;
};

struct SaveArchive {
    u32 schema_version = kSaveArchiveSchemaVersion;
    core::Str profile_id;
    std::vector<SaveSlotRecord> slots;
    std::vector<SaveSection> archive_sections;

    [[nodiscard]] const SaveSlotRecord* FindSlot(core::StrView id) const noexcept;
    [[nodiscard]] SaveSlotRecord* FindSlotMut(core::StrView id) noexcept;
    void UpsertSlot(SaveSlotRecord slot);
    bool RemoveSlot(core::StrView id) noexcept;

    [[nodiscard]] const SaveSection* FindSection(core::StrView ns, SectionKind kind) const noexcept;
    void UpsertSection(SaveSection section);
    bool RemoveSection(core::StrView ns, SectionKind kind) noexcept;
};

struct SaveArchiveLimits {
    u64 max_archive_bytes = kDefaultMaxSaveArchiveBytes;
};

[[nodiscard]] core::StrView SaveArchiveErrorName(SaveArchiveError err) noexcept;

[[nodiscard]] Expected<std::vector<byte>, SaveArchiveError> EncodeSaveArchive(const SaveArchive& archive);
[[nodiscard]] Expected<SaveArchive, SaveArchiveError> DecodeSaveArchive(ByteSpan encoded,
                                                                        SaveArchiveLimits limits = {});

// Narrow swappable persistence seam for dynamic save slots.
class ISaveSlotStore {
public:
    virtual ~ISaveSlotStore() = default;

    [[nodiscard]] virtual std::vector<core::Str> ListSlotIds() const = 0;
    [[nodiscard]] virtual Expected<SaveSlotRecord, SaveArchiveError> LoadSlot(core::StrView id) const = 0;
    [[nodiscard]] virtual Expected<void, SaveArchiveError> SaveSlot(SaveSlotRecord record) = 0;
    virtual bool DeleteSlot(core::StrView id) = 0;
    [[nodiscard]] virtual SaveArchive ExportArchive() const = 0;
    [[nodiscard]] virtual Expected<void, SaveArchiveError> ImportArchive(const SaveArchive& archive) = 0;
};

// In-memory reference implementation with zero slot-count or payload-size caps.
class MemorySaveSlotStore final : public ISaveSlotStore {
public:
    explicit MemorySaveSlotStore(core::Str profile_id = "default");

    [[nodiscard]] std::vector<core::Str> ListSlotIds() const override;
    [[nodiscard]] Expected<SaveSlotRecord, SaveArchiveError> LoadSlot(core::StrView id) const override;
    [[nodiscard]] Expected<void, SaveArchiveError> SaveSlot(SaveSlotRecord record) override;
    bool DeleteSlot(core::StrView id) override;
    [[nodiscard]] SaveArchive ExportArchive() const override { return m_archive; }
    [[nodiscard]] Expected<void, SaveArchiveError> ImportArchive(const SaveArchive& archive) override;

private:
    SaveArchive m_archive;
};

} // namespace io
