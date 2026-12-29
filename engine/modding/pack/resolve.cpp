#include "pack.hpp"

#include <ankerl/unordered_dense.h>
#include <utility>

namespace sdk {

namespace internal {

[[nodiscard]] Opt<PackProblem> ValidateTotalConversionExclusivity(Span<const PackResolveEntry> packs,
                                                                  ankerl::unordered_dense::set<StrView>& replaced,
                                                                  Str& out_tc_id) {
    for (const PackResolveEntry& pack : packs) {
        for (const Str& rep : pack.replaces) {
            if (!rep.empty() && rep != pack.id) replaced.insert(rep);
        }
    }
    for (const PackResolveEntry& pack : packs) {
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

[[nodiscard]] Opt<PackProblem> ValidateSdkCompatibility(Span<const PackResolveEntry> packs,
                                                        const ankerl::unordered_dense::set<StrView>& replaced,
                                                        io::Version current_sdk_version) {
    for (const PackResolveEntry& pack : packs) {
        if (replaced.contains(pack.id)) continue;
        if (pack.sdk_api_version.major != current_sdk_version.major ||
            pack.sdk_api_version.minor > current_sdk_version.minor) {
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

Expected<PackPlan, PackProblem> ResolveCanonicalPackOrder(Span<const PackResolveEntry> packs,
                                                          io::Version current_sdk_version, io::PackageOrder order) {
    ankerl::unordered_dense::set<StrView> replaced;
    Str active_tc_id;
    if (auto tc_err = internal::ValidateTotalConversionExclusivity(packs, replaced, active_tc_id)) {
        return std::unexpected(std::move(*tc_err));
    }
    if (!active_tc_id.empty()) {
        for (const PackResolveEntry& pack : packs) {
            if (pack.kind == PackKind::Base && pack.id != active_tc_id) replaced.insert(pack.id);
        }
    }
    if (auto incompat = internal::ValidateSdkCompatibility(packs, replaced, current_sdk_version)) {
        return std::unexpected(std::move(*incompat));
    }

    std::vector<io::Package> packages;
    ankerl::unordered_dense::map<Str, PackKind> kind_by_id;
    packages.reserve(packs.size());

    for (const PackResolveEntry& pack : packs) {
        io::Package pkg{};
        pkg.id = pack.id;
        pkg.version = pack.version;
        pkg.depends = pack.depends;
        pkg.optional_depends = pack.optional_depends;
        pkg.after = pack.after;
        pkg.conflicts = pack.conflicts;
        pkg.replaces = pack.replaces;
        pkg.tie_break_rank = PackKindRank(pack.kind);
        if (!active_tc_id.empty() && pack.id == active_tc_id) {
            for (const PackResolveEntry& other : packs) {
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
        plan.order.push_back(PlannedPack{entry.id, kind_by_id.at(entry.id), entry.level});
    }
    return plan;
}

Expected<PackPlan, PackProblem> ResolvePackLoadOrder(Span<const PackManifest> packs, io::Version current_sdk_version,
                                                     io::PackageOrder order) {
    std::vector<PackResolveEntry> entries;
    entries.reserve(packs.size());
    for (const PackManifest& pack : packs) {
        entries.push_back(PackResolveEntry{
            .id = pack.id,
            .kind = pack.kind,
            .version = pack.version,
            .sdk_api_version = pack.sdk_api_version,
            .depends = pack.dependencies,
            .optional_depends = {},
            .after = pack.load_after,
            .conflicts = pack.conflicts,
            .replaces = pack.replaces,
        });
    }
    return ResolveCanonicalPackOrder(entries, current_sdk_version, order);
}

} // namespace sdk
