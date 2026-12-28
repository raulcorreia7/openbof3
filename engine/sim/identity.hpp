#pragma once

// Canonical deterministic SimulationIdentity digest over ordered resolved packs,
// startup settings, runtime-global settings, and frozen registry state.
// Intentionally excludes runtime-per-user local preferences so presentation-only
// user changes never invalidate simulation replay or rollback history.

#include <engine/core/bytes.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <span>
#include <vector>

namespace sim {

struct PackIdentityEntry {
    core::StrView id{};
    core::SHA256Digest sha256{};
};

struct SimulationIdentity {
    core::SHA256Digest digest{};

    [[nodiscard]] constexpr bool IsZero() const noexcept {
        for (const core::u8 b : digest) {
            if (b != 0u) return false;
        }
        return true;
    }

    [[nodiscard]] core::Str ToHex() const { return core::FormatSha256Hex(digest); }

    [[nodiscard]] constexpr bool operator==(const SimulationIdentity&) const noexcept = default;
};

namespace internal {

inline void AppendLengthPrefixed(std::vector<core::byte>& out, core::StrView text) {
    core::AppendLe(out, static_cast<core::u64>(text.size()));
    const auto raw = std::as_bytes(std::span{text.data(), text.size()});
    out.insert(out.end(), raw.begin(), raw.end());
}

inline void AppendDigest(std::vector<core::byte>& out, const core::SHA256Digest& digest) {
    const auto raw = std::as_bytes(std::span{digest});
    out.insert(out.end(), raw.begin(), raw.end());
}

} // namespace internal

// Computes the order-sensitive simulation identity digest over:
//   1. Ordered resolved pack list [(id, sha256)]
//   2. Startup settings digest
//   3. Runtime-global settings digest
//   4. Frozen registry map digest
// Runtime-per-user local settings are excluded by construction.
[[nodiscard]] inline SimulationIdentity ComputeSimulationIdentity(
    core::Span<const PackIdentityEntry> ordered_packs, const core::SHA256Digest& startup_settings_digest,
    const core::SHA256Digest& runtime_global_settings_digest, const core::SHA256Digest& frozen_registry_digest) {
    constexpr core::StrView kDomainTag = "sim.identity.canonical";
    constexpr core::usize kFixedDigestCount = 3u;
    constexpr core::usize kPackRecordOverhead = sizeof(core::u64) * 2u + core::kSha256DigestSize;

    std::vector<core::byte> payload{};
    payload.reserve(kDomainTag.size() + sizeof(core::u64) * 2u + (ordered_packs.size() * kPackRecordOverhead) +
                    (kFixedDigestCount * core::kSha256DigestSize));

    internal::AppendLengthPrefixed(payload, kDomainTag);
    core::AppendLe(payload, static_cast<core::u64>(ordered_packs.size()));
    for (core::usize i = 0u; i < ordered_packs.size(); ++i) {
        core::AppendLe(payload, static_cast<core::u64>(i));
        internal::AppendLengthPrefixed(payload, ordered_packs[i].id);
        internal::AppendDigest(payload, ordered_packs[i].sha256);
    }
    internal::AppendDigest(payload, startup_settings_digest);
    internal::AppendDigest(payload, runtime_global_settings_digest);
    internal::AppendDigest(payload, frozen_registry_digest);

    return SimulationIdentity{.digest = core::Sha256(core::ByteSpan{payload})};
}

// Convenience overload hashing canonical byte slices for startup settings,
// runtime-global settings, and frozen registry state via core::Sha256.
[[nodiscard]] inline SimulationIdentity ComputeSimulationIdentity(core::Span<const PackIdentityEntry> ordered_packs,
                                                                  core::ByteSpan startup_settings_bytes,
                                                                  core::ByteSpan runtime_global_settings_bytes,
                                                                  core::ByteSpan frozen_registry_bytes) {
    return ComputeSimulationIdentity(ordered_packs, core::Sha256(startup_settings_bytes),
                                     core::Sha256(runtime_global_settings_bytes), core::Sha256(frozen_registry_bytes));
}

} // namespace sim
