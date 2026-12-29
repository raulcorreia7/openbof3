#pragma once

// Excludes runtime-per-user settings so presentation-only changes never invalidate replay or rollback.

#include <engine/core/scalars.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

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

[[nodiscard]] SimulationIdentity ComputeSimulationIdentity(core::Span<const PackIdentityEntry> ordered_packs,
                                                           const core::SHA256Digest& startup_settings_digest,
                                                           const core::SHA256Digest& runtime_global_settings_digest,
                                                           const core::SHA256Digest& frozen_registry_digest);

[[nodiscard]] SimulationIdentity ComputeSimulationIdentity(core::Span<const PackIdentityEntry> ordered_packs,
                                                           core::ByteSpan startup_settings_bytes,
                                                           core::ByteSpan runtime_global_settings_bytes,
                                                           core::ByteSpan frozen_registry_bytes);

} // namespace sim
