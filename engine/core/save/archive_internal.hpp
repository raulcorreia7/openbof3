#pragma once

#include <engine/core/bytes.hpp>
#include <engine/core/save/archive.hpp>

#include <optional>
#include <vector>

namespace io::detail {

template <std::unsigned_integral Length>
[[nodiscard]] std::optional<ByteSpan> ReadLengthPrefixedSpan(core::ByteReader& reader) noexcept {
    const auto length = reader.Le<Length>();
    if (!length || *length > reader.Remaining()) return std::nullopt;
    return reader.Take(static_cast<usize>(*length));
}

[[nodiscard]] inline std::optional<core::Str> ReadString(core::ByteReader& reader) {
    return ReadLengthPrefixedSpan<u32>(reader).transform(
        [](ByteSpan bytes) { return core::Str{reinterpret_cast<const char*>(bytes.data()), bytes.size()}; });
}

[[nodiscard]] Expected<void, SaveArchiveError> ValidateSlotUniqueness(const std::vector<SaveSlotRecord>& slots);

} // namespace io::detail
