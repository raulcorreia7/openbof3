#pragma once

// OpenBOF3 SDK pack.toml manifest parser, load-order resolver, and conflict checker.

#include <foundation/io/packages.hpp>
#include <openbof3/sdk/types.hpp>

#include <vector>

namespace openbof3::sdk {

enum class PackKind : u8 {
    Base = 0,
    Dlc,
    Mod,
    TotalConversion,
};

struct PackManifest {
    Str id;
    foundation::io::version version{};
    foundation::io::version sdk_api_version{};
    PackKind kind = PackKind::Mod;
    std::vector<foundation::io::dependency> dependencies;
    std::vector<Str> load_after;
    std::vector<Str> conflicts;
    std::vector<Str> replaces;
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
    u32 priority_level = 0;

    auto operator<=>(const PlannedPack&) const = default;
};

struct PackPlan {
    std::vector<PlannedPack> order;
    std::vector<Str> replaced_ids;
};

[[nodiscard]] Expected<PackManifest, PackError> parse_pack_manifest(StrView toml_text);

[[nodiscard]] Expected<PackPlan, PackProblem> resolve_pack_load_order(Span<const PackManifest> packs,
                                                                      foundation::io::version current_sdk_version);

// Key-level deep merge for TOML data/ and locales/ layers (higher-index layers patch keys without clobbering siblings).
[[nodiscard]] Expected<Str, PackError> deep_merge_toml_layers(Span<const StrView> toml_layers);

} // namespace openbof3::sdk
