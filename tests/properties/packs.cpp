#include "trial.hpp"

#include <array>
#include <sdk/pack.hpp>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace {
using namespace sdk;
using io::PackageOrder;
using io::Version;

std::string PackId(usize index) {
    return "pack_" + std::to_string(index);
}

usize RequestPosition(const PackPlan& plan, std::string_view id) {
    for (usize i = 0; i < plan.order.size(); ++i)
        if (plan.order[i].id == id) return i;
    return plan.order.size();
}

std::vector<PackManifest> BuildRandomPacks(properties::Random& random) {
    const usize count = 3 + static_cast<usize>(random.Range(0, 4));
    std::vector<PackManifest> packs(count);
    for (usize i = 0; i < count; ++i) {
        auto& pack = packs[i];
        pack.id = PackId(i);
        pack.version = {1, static_cast<u32>(random.Range(0, 2)), 0};
        pack.sdk_api_version = {1, 0, 0};
        pack.kind = static_cast<PackKind>(random.Range(0, 2));
        if (i == 0) continue;
        const auto target = static_cast<usize>(random.Range(0, i - 1));
        if (random.NextU32() % 3u == 0u)
            pack.load_after.push_back(PackId(target));
        else
            pack.dependencies.emplace_back(PackId(target), packs[target].version);
    }
    packs[0].load_after.emplace_back("absent_pack");
    return packs;
}

void CheckPlanConstraints(const std::vector<PackManifest>& packs, const PackPlan& plan, std::string_view label) {
    for (const auto& pack : packs) {
        const usize dependent = RequestPosition(plan, pack.id);
        properties::Check(dependent < plan.order.size(), label);
        for (const auto& dependency : pack.dependencies)
            properties::Check(RequestPosition(plan, dependency.id) < dependent, label);
        for (const auto& after : pack.load_after) {
            const usize prerequisite = RequestPosition(plan, after);
            properties::Check(prerequisite == plan.order.size() || prerequisite < dependent, label);
        }
    }
}

void ExpectPackProblem(const std::vector<PackManifest>& input, const Version& host_sdk, PackProblemKind kind,
                       std::string_view pack, std::string_view other, std::string_view label) {
    for (const PackageOrder order : std::array{PackageOrder::ByLevel, PackageOrder::ByRequest}) {
        const auto result = ResolvePackLoadOrder(input, host_sdk, order);
        properties::Check(!result.has_value(), label);
        properties::Check(result.error().kind == kind, label);
        properties::Check(result.error().pack_id == pack, label);
        properties::Check(result.error().other_id == other, label);
    }
}

void CheckPackProblems(const std::vector<PackManifest>& packs, const Version& host_sdk) {
    auto missing = packs;
    missing[0].dependencies.push_back({"missing_required", {1, 0, 0}});
    ExpectPackProblem(missing, host_sdk, PackProblemKind::MissingDependency, packs[0].id, "missing_required",
                      "missing mandatory dependency rejected");

    auto too_old = packs;
    too_old.back().dependencies.push_back({packs[0].id, {2, 0, 0}});
    ExpectPackProblem(too_old, host_sdk, PackProblemKind::VersionTooOld, packs.back().id, packs[0].id,
                      "dependency Version too old rejected");

    auto conflicting = packs;
    conflicting[0].conflicts.push_back(packs[1].id);
    ExpectPackProblem(conflicting, host_sdk, PackProblemKind::Conflict, packs[0].id, packs[1].id,
                      "declared conflict rejected");

    auto dual_tc = packs;
    dual_tc[0].kind = PackKind::TotalConversion;
    dual_tc[1].kind = PackKind::TotalConversion;
    ExpectPackProblem(dual_tc, host_sdk, PackProblemKind::Conflict, dual_tc[1].id, dual_tc[0].id,
                      "dual total_conversion rejected");
}

u8 KindRank(PackKind kind) noexcept {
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
} // namespace

void properties::CheckPacks(Random& random) {
    const Version host_sdk{1, 2, 0};
    const auto packs = BuildRandomPacks(random);
    const usize count = packs.size();

    const auto level_plan = ResolvePackLoadOrder(packs, host_sdk, PackageOrder::ByLevel);
    const auto request_plan = ResolvePackLoadOrder(packs, host_sdk, PackageOrder::ByRequest);
    properties::Check(level_plan && request_plan, "valid DAG resolves");
    properties::Check(level_plan->order.size() == count && request_plan->order.size() == count,
                      "plan contains every pack exactly once");
    properties::Check(level_plan->replaced_ids.empty() && request_plan->replaced_ids.empty(),
                      "replaced_ids empty without replaces");
    properties::Check(RequestPosition(*request_plan, "absent_pack") == count, "absent load_after is optional");

    for (usize i = 1; i < count; ++i)
        properties::Check(std::tuple(level_plan->order[i - 1].priority_level, KindRank(level_plan->order[i - 1].kind),
                                     level_plan->order[i - 1].id) < std::tuple(level_plan->order[i].priority_level,
                                                                               KindRank(level_plan->order[i].kind),
                                                                               level_plan->order[i].id),
                          "by_level sorts by (level, kind, id)");

    CheckPlanConstraints(packs, *level_plan, "by_level honors dependencies and load_after");
    CheckPlanConstraints(packs, *request_plan, "by_request honors dependencies and load_after");

    auto shuffled = packs;
    for (usize i = count - 1; i > 0; --i) std::swap(shuffled[i], shuffled[static_cast<usize>(random.Range(0, i))]);
    const auto permuted_level = ResolvePackLoadOrder(shuffled, host_sdk, PackageOrder::ByLevel);
    properties::Check(permuted_level.has_value() && permuted_level->order == level_plan->order,
                      "by_level deterministic across input permutation");
    const auto permuted_request = ResolvePackLoadOrder(shuffled, host_sdk, PackageOrder::ByRequest);
    const auto repeated_request = ResolvePackLoadOrder(shuffled, host_sdk, PackageOrder::ByRequest);
    properties::Check(permuted_request && repeated_request, "permuted request resolves");
    properties::Check(permuted_request->order == repeated_request->order, "by_request deterministic");
    CheckPlanConstraints(packs, *permuted_request, "permuted by_request honors dependencies and load_after");

    CheckPackProblems(packs, host_sdk);
}
