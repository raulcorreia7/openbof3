#pragma once

// Portable in-memory snapshot codec for per-mod save blobs and persistent option values.
// Wire format: deterministic little-endian, versioned, tagged sections with explicit counts and lengths.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <ankerl/unordered_dense.h>
#include <functional>
#include <optional>
#include <vector>

namespace sim {

using core::byte;
using core::ByteSpan;
using core::i32;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::u32;

inline constexpr u32 kModStateFormatMagic = 0x53444F4Du; // "MODS" little-endian bytes
inline constexpr u32 kModStateFormatVersion = 1u;

struct ModKeyHash : ankerl::unordered_dense::hash<StrView> {
    using is_transparent = void;
};

struct ModSaveStore {
    ankerl::unordered_dense::map<Str, std::vector<byte>, ModKeyHash, std::equal_to<>> blobs;

    void Set(StrView mod_id, ByteSpan data) { blobs[Str(mod_id)].assign(data.begin(), data.end()); }

    [[nodiscard]] Opt<ByteSpan> get(StrView mod_id) const noexcept {
        const auto it = blobs.find(mod_id);
        if (it == blobs.end()) return std::nullopt;
        return ByteSpan{it->second.data(), it->second.size()};
    }

    void clear() { blobs.clear(); }
};

struct ModSetting {
    Str mod_id;
    Str id;
    i32 value = 0;

    [[nodiscard]] friend bool operator==(const ModSetting&, const ModSetting&) = default;
};

struct ModStateSnapshot {
    ModSaveStore saves;
    std::vector<ModSetting> settings;

    [[nodiscard]] friend bool operator==(const ModStateSnapshot& lhs, const ModStateSnapshot& rhs) {
        return lhs.saves.blobs == rhs.saves.blobs && lhs.settings == rhs.settings;
    }
};

// Deterministic encoding: save blobs sort by mod_id; settings sort by (mod_id, id, value).
[[nodiscard]] std::vector<byte> EncodeModState(const ModSaveStore& saves, Span<const ModSetting> settings);
[[nodiscard]] std::vector<byte> EncodeModState(const ModStateSnapshot& state);

// Atomic decode: on failure outputs remain unchanged. Rejects unknown versions, duplicate keys, and truncation.
// On success settings are returned sorted by (mod_id, id, value).
[[nodiscard]] bool DecodeModState(ByteSpan data, ModSaveStore& saves, std::vector<ModSetting>& settings);
[[nodiscard]] bool DecodeModState(ByteSpan data, ModStateSnapshot& state);

} // namespace sim
