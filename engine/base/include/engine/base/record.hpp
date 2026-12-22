#pragma once

#include <engine/base/bytes.hpp>
#include <engine/base/hash.hpp>
#include <engine/base/scalars.hpp>

#include <expected>
#include <span>
#include <vector>

namespace core {

// Identity of a framed record. The tag is a four-character code stored in
// little-endian byte order; version selects the payload schema owned by the caller.
struct RecordContract {
    core::u32 tag = 0;
    core::u32 version = 0;
};

// Wire header is 20 bytes in little-endian order: tag (u32), version (u32),
// payload length (u64), payload CRC-32 (u32). The CRC covers only the payload.
inline constexpr core::usize kRecordVersionOffset = sizeof(core::u32);
inline constexpr core::usize kRecordSizeOffset = kRecordVersionOffset + sizeof(core::u32);
inline constexpr core::usize kRecordChecksumOffset = kRecordSizeOffset + sizeof(core::u64);
inline constexpr core::usize kRecordHeaderSize = kRecordChecksumOffset + sizeof(core::u32);

enum class RecordError : core::u8 {
    Truncated,
    BadTag,
    UnsupportedVersion,
    SizeMismatch,
    ChecksumMismatch,
};

// Appends the contract header and the caller's payload bytes.
inline void AppendRecord(std::vector<core::byte>& out, RecordContract contract, std::span<const core::byte> payload) {
    out.reserve(out.size() + kRecordHeaderSize + payload.size());
    AppendLe<core::u32>(out, contract.tag);
    AppendLe<core::u32>(out, contract.version);
    AppendLe<core::u64>(out, static_cast<core::u64>(payload.size()));
    AppendLe<core::u32>(out, Crc32(payload));
    out.insert(out.end(), payload.begin(), payload.end());
}

// Checks header length, tag, version, declared payload length and CRC-32 in
// that order. Success returns a non-owning view of the payload inside bytes.
[[nodiscard]] inline std::expected<std::span<const core::byte>, RecordError>
ReadRecord(std::span<const core::byte> bytes, RecordContract contract) noexcept {
    if (bytes.size() < kRecordHeaderSize) return std::unexpected(RecordError::Truncated);
    if (LoadLe<core::u32>(bytes.data()) != contract.tag) return std::unexpected(RecordError::BadTag);
    if (LoadLe<core::u32>(bytes.data() + kRecordVersionOffset) != contract.version) {
        return std::unexpected(RecordError::UnsupportedVersion);
    }
    const auto payload_size = LoadLe<core::u64>(bytes.data() + kRecordSizeOffset);
    const auto checksum = LoadLe<core::u32>(bytes.data() + kRecordChecksumOffset);
    const auto payload = bytes.subspan(kRecordHeaderSize);
    if (payload_size != static_cast<core::u64>(payload.size())) {
        return std::unexpected(RecordError::SizeMismatch);
    }
    if (Crc32(payload) != checksum) return std::unexpected(RecordError::ChecksumMismatch);
    return payload;
}

} // namespace core
