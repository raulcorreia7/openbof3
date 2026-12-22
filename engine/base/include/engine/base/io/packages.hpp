#pragma once

#include <engine/base/scalars.hpp>

#include <compare>
#include <cstdint>
#include <expected>
#include <string>
#include <vector>

namespace io {

struct Version {
    core::u32 major = 0;
    core::u32 minor = 0;
    core::u32 patch = 0;
    auto operator<=>(const Version&) const = default;
};

struct Dependency {
    std::string id;
    io::Version minimum;
};

// A content package as its manifest declares it. Parsing the manifest is the owner's job.
struct Package {
    std::string id;
    io::Version version;
    std::vector<Dependency> depends; // must be present, at least this version, and load first
    std::vector<std::string> after;  // load first if present; orders packages without requiring them
    std::vector<std::string> conflicts;
};

struct PlannedPackage {
    std::string id;
    core::u32 level; // 0 for packages that depend on nothing; one above the highest package they follow
    auto operator<=>(const PlannedPackage&) const = default;
};

struct PackageProblem {
    enum class Kind : core::u8 { DuplicateId, MissingDependency, VersionTooOld, Conflict, Cycle };
    Kind what;
    std::string package;
    std::string other;
    auto operator<=>(const PackageProblem&) const = default;
};

enum class PackageOrder : core::u8 {
    ByLevel,   // Default: sorted by (level, id) for deterministic level-based VFS priority.
    ByRequest, // Dependencies and after first; caller input order breaks ties (last listed wins).
};

// Orders packages by their declared dependencies. With by_level (default), packages are sorted by
// (level, id) so mounting at a VFS priority derived from level overrides predecessors while
// same-level overlaps stay explicit. With by_request, dependencies and after entries still precede
// their dependents. Each request brings its prerequisites forward in request order.
// The level always records dependency depth. Use plan position for by_request mount priority.
// Problems are checked in three phases, and the first problem of the first failing phase is
// returned: duplicate ids (the smallest), then each package's dependencies (in order: missing, too
// old) and conflicts, packages taken in id order, then cycles, starting from packages in id order.
[[nodiscard]] std::expected<std::vector<PlannedPackage>, PackageProblem>
PlanPackages(const std::vector<Package>& packages, PackageOrder order = PackageOrder::ByLevel);

} // namespace io
