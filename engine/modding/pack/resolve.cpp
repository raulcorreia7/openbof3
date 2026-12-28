#include "pack.hpp"

#include <ankerl/unordered_dense.h>
#include <set>
#include <utility>

namespace sdk {

namespace internal {

[[nodiscard]] constexpr u8 PackKindRank(PackKind kind) noexcept {
    switch (kind) {
    case PackKind::TotalConversion:
        return 0u;
    case PackKind::Base:
        return 0u;
    case PackKind::Dlc:
        return 1u;
    case PackKind::Mod:
        return 2u;
    }
    return 2u;
}

[[nodiscard]] Opt<PackProblem> ValidateSdkCompatibility(Span<const PackManifest> packs,
                                                        io::Version current_sdk_version) {
    for (const PackManifest& pack : packs) {
        const bool major_mismatch = pack.sdk_api_version.major != current_sdk_version.major;
        const bool minor_too_new = pack.sdk_api_version.minor > current_sdk_version.minor;
        if (major_mismatch || minor_too_new) {
            return PackProblem{
                PackProblemKind::IncompatibleSdkApi,
                pack.id,
                {},
                "pack requires incompatible sdk_api_version",
            };
        }
    }
    return std::nullopt;
}

[[nodiscard]] Opt<PackProblem> ValidateTotalConversionExclusivity(Span<const PackManifest> packs, Str& out_tc_id) {
    std::set<StrView> replaced;
    for (const PackManifest& pack : packs) {
        for (const Str& rep : pack.replaces) {
            if (!rep.empty() && rep != pack.id) replaced.insert(rep);
        }
    }
    for (const PackManifest& pack : packs) {
        if (replaced.contains(pack.id) || pack.kind != PackKind::TotalConversion) continue;
        if (!out_tc_id.empty()) {
            return PackProblem{
                PackProblemKind::Conflict,
                pack.id,
                out_tc_id,
                "at most one total_conversion pack may be active at a time",
            };
        }
        out_tc_id = pack.id;
    }
    return std::nullopt;
}

[[nodiscard]] Str DescribePackageProblem(PackProblemKind kind, const io::PackageProblem& prob) {
    switch (kind) {
    case PackProblemKind::Conflict:
        return "pack '" + prob.package + "' conflicts with '" + prob.other + "'";
    case PackProblemKind::MissingDependency:
        return "pack '" + prob.package + "' missing dependency '" + prob.other + "'";
    case PackProblemKind::VersionTooOld:
        return "pack '" + prob.package + "' requires newer version of '" + prob.other + "'";
    case PackProblemKind::Cycle:
        return "dependency cycle involving '" + prob.package + "'";
    case PackProblemKind::DuplicateID:
        return "duplicate pack id '" + prob.package + "'";
    case PackProblemKind::IncompatibleSdkApi:
        return "pack '" + prob.package + "' requires incompatible sdk_api_version";
    }
    return "pack resolution error";
}

[[nodiscard]] PackProblemKind MapPackageProblemKind(io::PackageProblem::Kind k) noexcept {
    switch (k) {
    case io::PackageProblem::Kind::DuplicateId:
        return PackProblemKind::DuplicateID;
    case io::PackageProblem::Kind::MissingDependency:
        return PackProblemKind::MissingDependency;
    case io::PackageProblem::Kind::VersionTooOld:
        return PackProblemKind::VersionTooOld;
    case io::PackageProblem::Kind::Conflict:
        return PackProblemKind::Conflict;
    case io::PackageProblem::Kind::Cycle:
        return PackProblemKind::Cycle;
    }
    return PackProblemKind::Conflict;
}

} // namespace internal

Expected<PackPlan, PackProblem> ResolvePackLoadOrder(Span<const PackManifest> packs, io::Version current_sdk_version,
                                                     io::PackageOrder order) {
    if (auto incompat = internal::ValidateSdkCompatibility(packs, current_sdk_version)) {
        return std::unexpected(std::move(*incompat));
    }

    Str active_tc_id;
    if (auto tc_err = internal::ValidateTotalConversionExclusivity(packs, active_tc_id)) {
        return std::unexpected(std::move(*tc_err));
    }

    std::vector<io::Package> packages;
    ankerl::unordered_dense::map<Str, PackKind> kind_by_id;
    packages.reserve(packs.size());

    for (const PackManifest& pack : packs) {
        io::Package pkg{};
        pkg.id = pack.id;
        pkg.version = pack.version;
        pkg.depends = pack.dependencies;
        pkg.after = pack.load_after;
        pkg.conflicts = pack.conflicts;
        pkg.replaces = pack.replaces;
        pkg.tie_break_rank = internal::PackKindRank(pack.kind);
        if (!active_tc_id.empty() && pack.id == active_tc_id) {
            for (const PackManifest& other : packs) {
                if (other.kind == PackKind::Base && other.id != active_tc_id) {
                    pkg.replaces.push_back(other.id);
                }
            }
        }
        packages.push_back(std::move(pkg));
        kind_by_id.emplace(pack.id, pack.kind);
    }

    PackPlan plan{};
    auto planned = io::PlanPackages(packages, order, &plan.replaced_ids);
    if (!planned) {
        const auto& prob = planned.error();
        const PackProblemKind kind = internal::MapPackageProblemKind(prob.what);
        return std::unexpected(PackProblem{
            kind,
            prob.package,
            prob.other,
            internal::DescribePackageProblem(kind, prob),
        });
    }

    plan.order.reserve(planned->size());
    for (const auto& entry : *planned) {
        plan.order.push_back(PlannedPack{
            entry.id,
            kind_by_id.at(entry.id),
            entry.level,
        });
    }
    return plan;
}

} // namespace sdk
