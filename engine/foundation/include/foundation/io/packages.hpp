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
    std::vector<dependency> depends;  // must be present, at least this version, and load first
    std::vector<std::string> after;   // load first if present; orders packages without requiring them
    std::vector<std::string> conflicts;
};

struct planned_package {
    std::string id;
    std::uint32_t level; // 0 for packages that depend on nothing; one above the highest package they follow
    auto operator<=>(const planned_package&) const = default;
};

struct package_problem {
    enum class kind { duplicate_id, missing_dependency, version_too_old, conflict, cycle };
    kind what;
    std::string package;
    std::string other;
    auto operator<=>(const package_problem&) const = default;
};

// Orders packages by their declared dependencies, sorted by (level, id). Mount each package at a
// vfs priority derived from its level: a package then overrides what it follows, and two packages
// on one level that touch the same file are ambiguous until one declares the other in after.
// Problems are checked in three phases, and the first problem of the first failing phase is
// returned: duplicate ids (the smallest), then each package's dependencies (in order: missing, too
// old) and conflicts, packages taken in id order, then cycles, starting from packages in id order.
[[nodiscard]] std::expected<std::vector<planned_package>, package_problem> plan_packages(const std::vector<package>& packages);

}
