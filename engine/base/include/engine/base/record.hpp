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
struct record_contract {
    core::u32 tag = 0;
    core::u32 version = 0;
};

// Wire header is 20 bytes in little-endian order: tag (u32), version (u32),
// payload length (u64), payload CRC-32 (u32). The CRC covers only the payload.
inline constexpr core::usize record_header_size = 4u + 4u + 8u + 4u;

enum class record_error : core::u8 {
    truncated,
    bad_tag,
    unsupported_version,
    size_mismatch,
    checksum_mismatch,
};

// Appends the contract header and the caller's payload bytes.
inline void append_record(std::vector<core::byte>& out, record_contract contract, std::span<const core::byte> payload) {
    out.reserve(out.size() + record_header_size + payload.size());
    append_le<core::u32>(out, contract.tag);
    append_le<core::u32>(out, contract.version);
    append_le<core::u64>(out, static_cast<core::u64>(payload.size()));
    append_le<core::u32>(out, crc32(payload));
    out.insert(out.end(), payload.begin(), payload.end());
}

// Checks header length, tag, version, declared payload length and CRC-32 in
// that order. Success returns a non-owning view of the payload inside bytes.
[[nodiscard]] inline std::expected<std::span<const core::byte>, record_error>
read_record(std::span<const core::byte> bytes, record_contract contract) noexcept {
    if (bytes.size() < record_header_size) return std::unexpected(record_error::truncated);
    if (load_le<core::u32>(bytes.data()) != contract.tag) return std::unexpected(record_error::bad_tag);
    if (load_le<core::u32>(bytes.data() + 4u) != contract.version) {
        return std::unexpected(record_error::unsupported_version);
    }
    const auto payload_size = load_le<core::u64>(bytes.data() + 8u);
    const auto checksum = load_le<core::u32>(bytes.data() + 16u);
    const auto payload = bytes.subspan(record_header_size);
    if (payload_size != static_cast<core::u64>(payload.size())) {
        return std::unexpected(record_error::size_mismatch);
    }
    if (crc32(payload) != checksum) return std::unexpected(record_error::checksum_mismatch);
    return payload;
}

} // namespace core
