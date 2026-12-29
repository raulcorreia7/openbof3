#pragma once

// Engine SDK pack.toml manifest parser, load-order resolver, and conflict checker.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/packages.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <limits>
#include <memory>
#include <vector>

namespace sdk {

using core::Expected;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::u32;
using core::u8;
using core::usize;

enum class PackKind : u8 {
    Base = 0,
    Dlc,
    Mod,
    TotalConversion,
};

[[nodiscard]] constexpr u8 PackKindRank(PackKind kind) noexcept {
    switch (kind) {
    case PackKind::TotalConversion:
    case PackKind::Base:
        return 0u;
    case PackKind::Dlc:
        return 1u;
    case PackKind::Mod:
        return 2u;
    }
    return 2u;
}

inline constexpr u32 kPackFormatVersion = 1u;

struct PackManifest {
    u32 format_version = 1u;
    Str id;
    io::Version version{};
    io::Version sdk_api_version{};
    PackKind kind = PackKind::Mod;
    std::vector<io::Dependency> dependencies;
    std::vector<Str> load_after;
    std::vector<Str> conflicts;
    std::vector<Str> replaces;
    std::vector<Str> capabilities;
    Str content_digest;
};

struct PackError {
    Str message;
};

enum class PackProblemKind : u8 {
    IncompatibleSdkApi = 0,
    DuplicateID,
    MissingDependency,
    VersionTooOld,
    Conflict,
    Cycle,
};

struct PackProblem {
    PackProblemKind kind = PackProblemKind::IncompatibleSdkApi;
    Str pack_id;
    Str other_id;
    Str detail;
};

struct PlannedPack {
    Str id;
    PackKind kind = PackKind::Mod;
    u32 priority_level = 0; // Dependency depth. For by_request mounting, use the index in PackPlan::order.

    auto operator<=>(const PlannedPack&) const = default;
};

struct PackPlan {
    std::vector<PlannedPack> order;
    std::vector<Str> replaced_ids;
};

inline constexpr u32 kCookManifestFormatVersion = 1u;

struct CookEntryDigest {
    Str path;
    Str sha256;
};

struct CookManifest {
    u32 format_version = 0u;
    std::vector<io::PathAlias> aliases;   // normalized and sorted by logical path
    std::vector<CookEntryDigest> entries; // entries carrying a validated sha256 digest
};

struct PackResolveEntry {
    Str id;
    PackKind kind = PackKind::Mod;
    io::Version version{};
    io::Version sdk_api_version{};
    std::vector<io::Dependency> depends;
    std::vector<io::Dependency> optional_depends;
    std::vector<Str> after;
    std::vector<Str> conflicts;
    std::vector<Str> replaces;
};

[[nodiscard]] Expected<PackKind, PackError> ParsePackKind(StrView text);
[[nodiscard]] Expected<PackManifest, PackError> ParsePackManifest(StrView toml_text);

// Parses cook_manifest.json (format_version = 1) and validates alias paths, uniqueness, acyclicity,
// and optional entries sha256 fields as 64 lowercase hex characters.
[[nodiscard]] Expected<CookManifest, PackError> ParseCookManifest(StrView json_text);

// Wraps a pack mount with validated aliases from its optional cook_manifest.json (format_version = 1).
// Returns provider unchanged when cook_manifest.json is absent or defines no aliases.
// Reads at most min(limit, 64 MiB) bytes.
[[nodiscard]] Expected<std::shared_ptr<const io::Mount>, PackError>
WrapPackMount(std::shared_ptr<const io::Mount> provider, Opt<Str>* manifest_text = nullptr,
              usize limit = std::numeric_limits<usize>::max());

[[nodiscard]] Expected<PackPlan, PackProblem>
ResolveCanonicalPackOrder(Span<const PackResolveEntry> packs, io::Version current_sdk_version,
                          io::PackageOrder order = io::PackageOrder::ByLevel);

[[nodiscard]] Expected<PackPlan, PackProblem> ResolvePackLoadOrder(Span<const PackManifest> packs,
                                                                   io::Version current_sdk_version,
                                                                   io::PackageOrder order = io::PackageOrder::ByLevel);

// Key-level deep merge for TOML data/ and locales/ layers (higher-index layers patch keys without clobbering siblings).
[[nodiscard]] Expected<Str, PackError> DeepMergeTomlLayers(Span<const StrView> toml_layers);

} // namespace sdk
