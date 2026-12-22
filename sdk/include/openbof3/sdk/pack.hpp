#pragma once

// OpenBOF3 SDK pack.toml manifest parser, load-order resolver, and conflict checker.

#include <foundation/base/strings.hpp>
#include <foundation/base/types.hpp>
#include <foundation/io/packages.hpp>
#include <foundation/io/vfs.hpp>

#include <limits>
#include <memory>
#include <vector>

namespace openbof3::sdk {

using namespace foundation::types;

enum class PackKind : u8 {
    Base = 0,
    Dlc,
    Mod,
    TotalConversion,
};

inline constexpr u32 kPackFormatVersion = 2u;

struct PackManifest {
    u32 format_version = 1u;
    Str id;
    foundation::io::version version{};
    foundation::io::version sdk_api_version{};
    PackKind kind = PackKind::Mod;
    std::vector<foundation::io::dependency> dependencies;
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
    DuplicateId,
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

inline constexpr u32 kCookManifestFormatVersion = 2u;

struct CookManifest {
    u32 format_version = 0u;
    std::vector<foundation::io::path_alias> aliases; // normalized and sorted by logical path
};

[[nodiscard]] Expected<PackManifest, PackError> parse_pack_manifest(StrView toml_text);

// Parses cook_manifest.json (format_version = 1 or 2) and validates alias paths, uniqueness, and acyclicity.
// For format_version = 2, optional entries sha256 fields are validated as 64 lowercase hex characters.
[[nodiscard]] Expected<CookManifest, PackError> parse_cook_manifest(StrView json_text);

// Wraps a pack mount with validated aliases from its optional cook_manifest.json (format_version = 1 or 2).
// Returns provider unchanged when cook_manifest.json is absent or defines no aliases.
// Reads at most min(limit, 64 MiB) bytes.
[[nodiscard]] Expected<std::shared_ptr<const foundation::io::mount>, PackError>
wrap_pack_mount(std::shared_ptr<const foundation::io::mount> provider, Opt<Str>* manifest_text = nullptr,
                usize limit = std::numeric_limits<usize>::max());

[[nodiscard]] Expected<PackPlan, PackProblem>
resolve_pack_load_order(Span<const PackManifest> packs, foundation::io::version current_sdk_version,
                        foundation::io::package_order order = foundation::io::package_order::by_level);

// Key-level deep merge for TOML data/ and locales/ layers (higher-index layers patch keys without clobbering siblings).
[[nodiscard]] Expected<Str, PackError> deep_merge_toml_layers(Span<const StrView> toml_layers);

} // namespace openbof3::sdk
