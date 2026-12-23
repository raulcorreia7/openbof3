#pragma once

// I/O-free versioned encoding for PartyState. The archive is an explicit
// little-endian byte stream with a CRC-32 payload check; callers own storage
// and decide when to save or restore.

#include <bof3/party_state.hpp>
#include <bof3/types.hpp>

#include <expected>
#include <span>
#include <vector>

namespace bof3 {

enum class PartySaveError : u8 {
    None,
    Truncated,
    BadMagic,
    UnsupportedVersion,
    SizeMismatch,
    ChecksumMismatch,
    Malformed,
    InvalidState,
};

inline constexpr u32 kPartySaveMagic = 0x53503342u; // "B3PS" bytes in little-endian order
inline constexpr u32 kPartySaveVersion = 1u;
inline constexpr usize kPartySaveHeaderSize = 4u + 4u + 8u + 4u;

using PartyArchive = std::vector<byte>;

[[nodiscard]] std::expected<PartyArchive, PartySaveError> EncodePartyState(const PartyState& state);
[[nodiscard]] std::expected<PartyState, PartySaveError> DecodePartyState(std::span<const byte> bytes);
PartySaveError RestorePartyState(std::span<const byte> bytes, PartyState& target);

} // namespace bof3
