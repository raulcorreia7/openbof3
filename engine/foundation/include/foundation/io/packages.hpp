#pragma once

#include <compare>
#include <cstdint>
#include <expected>
#include <string>
#include <vector>

namespace foundation::io {

struct version {
    std::uint32_t major = 0;
    std::uint32_t minor = 0;
    std::uint32_t patch = 0;
    auto operator<=>(const version&) const = default;
};

struct dependency {
    std::string id;
    io::version minimum;
};

// A content package as its manifest declares it. Parsing the manifest is the owner's job.
struct package {
    std::string id;
    io::version version;
    std::vector<dependency> depends; // must be present, at least this version, and load first
    std::vector<std::string> after;  // load first if present; orders packages without requiring them
    std::vector<std::string> conflicts;
};

struct planned_package {
    std::string id;
    std::uint32_t level; // 0 for packages that depend on nothing; one above the highest package they follow
    auto operator<=>(const planned_package&) const = default;
};

struct package_problem {
    enum class kind : std::uint8_t { duplicate_id, missing_dependency, version_too_old, conflict, cycle };
    kind what;
    std::string package;
    std::string other;
    auto operator<=>(const package_problem&) const = default;
};

enum class package_order : std::uint8_t {
    by_level,   // Default: sorted by (level, id) for deterministic level-based VFS priority.
    by_request, // Dependencies and after first; caller input order breaks ties (last listed wins).
};

// Orders packages by their declared dependencies. With by_level (default), packages are sorted by
// (level, id) so mounting at a VFS priority derived from level overrides predecessors while
// same-level overlaps stay explicit. With by_request, dependencies and after entries still precede
// their dependents. Each request brings its prerequisites forward in request order.
// The level always records dependency depth. Use plan position for by_request mount priority.
// Problems are checked in three phases, and the first problem of the first failing phase is
// returned: duplicate ids (the smallest), then each package's dependencies (in order: missing, too
// old) and conflicts, packages taken in id order, then cycles, starting from packages in id order.
[[nodiscard]] std::expected<std::vector<planned_package>, package_problem>
plan_packages(const std::vector<package>& packages, package_order order = package_order::by_level);

} // namespace foundation::io
