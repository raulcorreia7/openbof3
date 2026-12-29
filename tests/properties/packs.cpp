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

std::string PackId(usize i) {
    return "pack_" + std::to_string(i);
}

usize RequestPos(const PackPlan& plan, std::string_view id) {
    for (usize i = 0; i < plan.order.size(); ++i)
        if (plan.order[i].id == id) return i;
    return plan.order.size();
}

void CheckConstraints(const std::vector<PackManifest>& packs, const PackPlan& plan, std::string_view label) {
    for (const auto& p : packs) {
        const usize dep = RequestPos(plan, p.id);
        properties::Check(dep < plan.order.size(), label);
        for (const auto& d : p.dependencies) properties::Check(RequestPos(plan, d.id) < dep, label);
        for (const auto& a : p.load_after) {
            const usize pre = RequestPos(plan, a);
            properties::Check(pre == plan.order.size() || pre < dep, label);
        }
    }
}

void ExpectProblem(const std::vector<PackManifest>& in, const Version& sdk_v, PackProblemKind kind,
                   std::string_view pack, std::string_view other, std::string_view label) {
    for (const PackageOrder ord : {PackageOrder::ByLevel, PackageOrder::ByRequest}) {
        const auto res = ResolvePackLoadOrder(in, sdk_v, ord);
        properties::Check(
            !res && res.error().kind == kind && res.error().pack_id == pack && res.error().other_id == other, label);
    }
}

u8 KindRank(PackKind k) noexcept {
    if (k == PackKind::TotalConversion || k == PackKind::Base) return u8{0};
    return k == PackKind::Dlc ? u8{1} : u8{2};
}
} // namespace

void properties::CheckPacks(Random& rng) {
    const Version host_sdk{1, 2, 0};
    const usize count = 3 + static_cast<usize>(rng.Range(0, 4));
    std::vector<PackManifest> packs(count);
    for (usize i = 0; i < count; ++i) {
        packs[i].id = PackId(i);
        packs[i].version = {1, static_cast<u32>(rng.Range(0, 2)), 0};
        packs[i].sdk_api_version = {1, 0, 0};
        packs[i].kind = static_cast<PackKind>(rng.Range(0, 2));
        if (i == 0) continue;
        const auto t = static_cast<usize>(rng.Range(0, i - 1));
        if (rng.NextU32() % 3u == 0u)
            packs[i].load_after.push_back(PackId(t));
        else
            packs[i].dependencies.emplace_back(PackId(t), packs[t].version);
    }
    packs[0].load_after.emplace_back("absent_pack");

    const auto lvl = ResolvePackLoadOrder(packs, host_sdk, PackageOrder::ByLevel);
    const auto req = ResolvePackLoadOrder(packs, host_sdk, PackageOrder::ByRequest);
    Check(lvl && req && lvl->order.size() == count && req->order.size() == count, "valid DAG resolves once per pack");
    Check(lvl->replaced_ids.empty() && req->replaced_ids.empty(), "replaced_ids empty without replaces");
    Check(RequestPos(*req, "absent_pack") == count, "absent load_after is optional");
    for (usize i = 1; i < count; ++i)
        Check(std::tuple(lvl->order[i - 1].priority_level, KindRank(lvl->order[i - 1].kind), lvl->order[i - 1].id) <
                  std::tuple(lvl->order[i].priority_level, KindRank(lvl->order[i].kind), lvl->order[i].id),
              "by_level sorts by (level, kind, id)");
    CheckConstraints(packs, *lvl, "by_level honors dependencies and load_after");
    CheckConstraints(packs, *req, "by_request honors dependencies and load_after");

    auto shuf = packs;
    for (usize i = count - 1; i > 0; --i) std::swap(shuf[i], shuf[static_cast<usize>(rng.Range(0, i))]);
    const auto p_lvl = ResolvePackLoadOrder(shuf, host_sdk, PackageOrder::ByLevel);
    const auto p_req = ResolvePackLoadOrder(shuf, host_sdk, PackageOrder::ByRequest);
    const auto r_req = ResolvePackLoadOrder(shuf, host_sdk, PackageOrder::ByRequest);
    Check(p_lvl && p_lvl->order == lvl->order, "by_level deterministic across permutation");
    Check(p_req && r_req && p_req->order == r_req->order, "by_request deterministic");
    CheckConstraints(packs, *p_req, "permuted by_request honors dependencies and load_after");

    auto missing = packs;
    missing[0].dependencies.push_back({"missing_required", {1, 0, 0}});
    ExpectProblem(missing, host_sdk, PackProblemKind::MissingDependency, packs[0].id, "missing_required",
                  "missing dep");
    auto old = packs;
    old.back().dependencies.push_back({packs[0].id, {2, 0, 0}});
    ExpectProblem(old, host_sdk, PackProblemKind::VersionTooOld, packs.back().id, packs[0].id, "version too old");
    auto conf = packs;
    conf[0].conflicts.push_back(packs[1].id);
    ExpectProblem(conf, host_sdk, PackProblemKind::Conflict, packs[0].id, packs[1].id, "declared conflict");
    auto dual = packs;
    dual[0].kind = dual[1].kind = PackKind::TotalConversion;
    ExpectProblem(dual, host_sdk, PackProblemKind::Conflict, dual[1].id, dual[0].id, "dual total_conversion");
}
