#pragma once

#include <foundation/base/bytes.hpp>
#include <foundation/base/hash.hpp>
#include <foundation/base/scalars.hpp>

#include <expected>
#include <span>
#include <vector>

namespace foundation::base {

// Identity of a framed record. The tag is a four-character code stored in
// little-endian byte order; version selects the payload schema owned by the caller.
struct record_contract {
    scalars::u32 tag = 0;
    scalars::u32 version = 0;
};

// Wire header is 20 bytes in little-endian order: tag (u32), version (u32),
// payload length (u64), payload CRC-32 (u32). The CRC covers only the payload.
inline constexpr scalars::usize record_header_size = 4u + 4u + 8u + 4u;

enum class record_error : scalars::u8 {
    truncated,
    bad_tag,
    unsupported_version,
    size_mismatch,
    checksum_mismatch,
};

// Appends the contract header and the caller's payload bytes.
inline void append_record(std::vector<scalars::byte>& out, record_contract contract,
                          std::span<const scalars::byte> payload) {
    out.reserve(out.size() + record_header_size + payload.size());
    append_le<scalars::u32>(out, contract.tag);
    append_le<scalars::u32>(out, contract.version);
    append_le<scalars::u64>(out, static_cast<scalars::u64>(payload.size()));
    append_le<scalars::u32>(out, crc32(payload));
    out.insert(out.end(), payload.begin(), payload.end());
}

// Checks header length, tag, version, declared payload length and CRC-32 in
// that order. Success returns a non-owning view of the payload inside bytes.
[[nodiscard]] inline std::expected<std::span<const scalars::byte>, record_error>
read_record(std::span<const scalars::byte> bytes, record_contract contract) noexcept {
    if (bytes.size() < record_header_size) return std::unexpected(record_error::truncated);
    if (load_le<scalars::u32>(bytes.data()) != contract.tag) return std::unexpected(record_error::bad_tag);
    if (load_le<scalars::u32>(bytes.data() + 4u) != contract.version) {
        return std::unexpected(record_error::unsupported_version);
    }
    const scalars::u64 payload_size = load_le<scalars::u64>(bytes.data() + 8u);
    const scalars::u32 checksum = load_le<scalars::u32>(bytes.data() + 16u);
    const auto payload = bytes.subspan(record_header_size);
    if (payload_size != static_cast<scalars::u64>(payload.size())) {
        return std::unexpected(record_error::size_mismatch);
    }
    if (crc32(payload) != checksum) return std::unexpected(record_error::checksum_mismatch);
    return payload;
}

} // namespace foundation::base
