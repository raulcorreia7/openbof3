#pragma once

#include <engine/core/strings.hpp>

#include <compare>
#include <vector>

namespace io {

struct Version {
    core::u32 major = 0;
    core::u32 minor = 0;
    core::u32 patch = 0;
    auto operator<=>(const Version&) const = default;
};

struct Dependency {
    core::Str id;
    io::Version minimum;
};

// A content package as its manifest declares it. Parsing the manifest is the owner's job.
struct Package {
    core::Str id;
    io::Version version;
    std::vector<Dependency> depends; // must be present, at least this version, and load first
    std::vector<core::Str> after;    // load first if present; orders packages without requiring them
    std::vector<core::Str> conflicts;
    std::vector<Dependency> optional_depends{}; // if present, must meet minimum version and load first
    std::vector<core::Str> replaces{};          // package IDs superseded and dropped before planning
    core::u8 tie_break_rank = 0u;               // secondary sort key (level, tie_break_rank, id) for ByLevel
};

struct PlannedPackage {
    core::Str id;
    core::u32 level; // 0 for packages that depend on nothing; one above the highest package they follow
    auto operator<=>(const PlannedPackage&) const = default;
};

struct PackageProblem {
    enum class Kind : core::u8 { DuplicateId, MissingDependency, VersionTooOld, Conflict, Cycle };
    Kind what;
    core::Str package;
    core::Str other;
    auto operator<=>(const PackageProblem&) const = default;
};

enum class PackageOrder : core::u8 {
    ByLevel,   // Default: sorted by (level, tie_break_rank, id) for deterministic level-based VFS priority.
    ByRequest, // Dependencies, optional_depends, and after first; caller input order breaks ties (last listed wins).
};

// Orders packages by their declared dependencies. Replaced package IDs are filtered out first and,
// when replaced_ids is non-null, recorded in sorted order. With ByLevel (default), active packages
// are sorted by (level, tie_break_rank, id) so mounting at a VFS priority derived from level
// overrides predecessors while same-level overlaps stay explicit. With ByRequest, dependencies,
// present optional_depends, and after entries still precede their dependents; each request brings
// its prerequisites forward in request order.
// Problems are checked in three phases, and the first problem of the first failing phase is
// returned: duplicate ids (the smallest), then each package's dependencies (in order: missing, too
// old), present optional dependencies (too old), and conflicts, packages taken in id order, then
// cycles, starting from packages in id order.
[[nodiscard]] core::Expected<std::vector<PlannedPackage>, PackageProblem>
PlanPackages(const std::vector<Package>& packages, PackageOrder order = PackageOrder::ByLevel,
             std::vector<core::Str>* replaced_ids = nullptr);

} // namespace io
