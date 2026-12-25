#include <openbof/sdk/pack.hpp>

#include <set>
#include <unordered_map>
#include <utility>

namespace openbof {

namespace {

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

} // namespace

Expected<PackPlan, PackProblem> ResolvePackLoadOrder(Span<const PackManifest> packs, io::Version current_sdk_version,
                                                     io::PackageOrder order) {
    if (auto incompat = ValidateSdkCompatibility(packs, current_sdk_version)) {
        return std::unexpected(std::move(*incompat));
    }

    std::set<Str> replaced_set;
    for (const PackManifest& pack : packs) {
        for (const Str& rep : pack.replaces) {
            replaced_set.insert(rep);
        }
    }

    std::vector<io::Package> packages;
    std::unordered_map<Str, PackKind> kind_by_id;
    std::set<Str> dropped_replaced;

    packages.reserve(packs.size());
    for (const PackManifest& pack : packs) {
        if (replaced_set.contains(pack.id)) {
            dropped_replaced.insert(pack.id);
            continue;
        }
        io::Package pkg{};
        pkg.id = pack.id;
        pkg.version = pack.version;
        pkg.depends = pack.dependencies;
        pkg.after = pack.load_after;
        pkg.conflicts = pack.conflicts;
        packages.push_back(std::move(pkg));
        kind_by_id.emplace(pack.id, pack.kind);
    }

    auto planned = io::PlanPackages(packages, order);
    if (!planned) {
        const auto& prob = planned.error();
        const PackProblemKind kind = MapPackageProblemKind(prob.what);
        return std::unexpected(PackProblem{
            kind,
            prob.package,
            prob.other,
            DescribePackageProblem(kind, prob),
        });
    }

    PackPlan plan{};
    plan.order.reserve(planned->size());
    for (const auto& entry : *planned) {
        plan.order.push_back(PlannedPack{
            entry.id,
            kind_by_id.at(entry.id),
            entry.level,
        });
    }
    plan.replaced_ids.assign(dropped_replaced.begin(), dropped_replaced.end());
    return plan;
}

} // namespace openbof
