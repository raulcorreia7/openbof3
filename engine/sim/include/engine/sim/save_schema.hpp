#pragma once

// Canonical save schema v2 envelope with deterministic little-endian binary codec,
// SHA-256 integrity digest (backed by Wuffs), string-ID keyed records, and mod diffing.

#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

#include <array>
#include <vector>

namespace sim {

using core::byte;
using core::ByteSpan;
using core::Expected;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

inline constexpr usize kSaveSchemaMagicSize = 4;
inline constexpr std::array<u8, kSaveSchemaMagicSize> kSaveSchemaMagic = {'O', 'B', 'S', '2'};
inline constexpr u32 kSaveSchemaVersion = 2U;
inline constexpr u64 kDefaultMaxSaveBytes = 256ULL * 1024ULL * 1024ULL;

enum class SaveSchemaError : u8 {
    BadMagic,
    UnsupportedSchema,
    Truncated,
    ChecksumMismatch,
    DuplicateKey,
    DuplicateMod,
    InvalidModRef,
    InvalidRecord,
    SizeLimitExceeded,
};

[[nodiscard]] StrView SaveSchemaErrorName(SaveSchemaError error) noexcept;

struct SaveModRef {
    Str pack_id;
    Str version;
    Str sha256;

    [[nodiscard]] bool operator==(const SaveModRef&) const = default;
};

enum class SaveModDiffKind : u8 {
    Missing,
    Changed,
    Added,
};

struct SaveModDiffEntry {
    SaveModDiffKind kind = SaveModDiffKind::Missing;
    Str pack_id;
    Opt<SaveModRef> saved;
    Opt<SaveModRef> active;

    [[nodiscard]] bool operator==(const SaveModDiffEntry&) const = default;
};

// Diff between saved and active mod lists.
// Compatible when no saved mods are missing or changed; newly added mods are permitted.
struct SaveModDiffReport {
    std::vector<SaveModDiffEntry> missing;
    std::vector<SaveModDiffEntry> changed;
    std::vector<SaveModDiffEntry> added;

    [[nodiscard]] bool Compatible() const noexcept { return missing.empty() && changed.empty(); }
    [[nodiscard]] bool empty() const noexcept { return missing.empty() && changed.empty() && added.empty(); }
};

struct SaveRecord {
    Str id;
    u32 type_tag = 0U;
    std::vector<byte> payload;

    [[nodiscard]] bool operator==(const SaveRecord&) const = default;
};

struct SaveEnvelope {
    std::array<u8, kSaveSchemaMagicSize> magic = kSaveSchemaMagic;
    u32 schema = kSaveSchemaVersion;
    u64 created_at = 0U;
    u64 play_seconds = 0U;
    std::vector<SaveModRef> mods;
    std::vector<SaveRecord> records;

    [[nodiscard]] const SaveRecord* FindRecord(StrView id) const noexcept;
    [[nodiscard]] SaveRecord* FindRecord(StrView id) noexcept;
    [[nodiscard]] Expected<void, SaveSchemaError> UpsertRecord(SaveRecord record);
    bool RemoveRecord(StrView id) noexcept;
    [[nodiscard]] SaveModDiffReport Diff(Span<SaveModRef> active_mods) const;
};

// Produces a deterministic report sorted by pack_id in each bucket.
[[nodiscard]] SaveModDiffReport DiffMods(Span<SaveModRef> saved_mods, Span<SaveModRef> active_mods);

// Encodes canonically (mods sorted by pack_id, records sorted by id) with a trailing SHA-256 digest.
[[nodiscard]] Expected<std::vector<byte>, SaveSchemaError> EncodeSaveV2(const SaveEnvelope& envelope);

// Verifies magic, schema version, bounds, trailing SHA-256 digest, and unique sorted IDs.
[[nodiscard]] Expected<SaveEnvelope, SaveSchemaError> DecodeSaveV2(ByteSpan encoded,
                                                                   u64 max_bytes = kDefaultMaxSaveBytes);

} // namespace sim
