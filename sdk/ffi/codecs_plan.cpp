#include <bof3/abi/mod_archive.h>
#include <engine/core/vfs/packages.hpp>

#include "codecs_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <limits>
#include <utility>
#include <vector>

namespace {

constexpr core::u32 kNoIndex = std::numeric_limits<core::u32>::max();
constexpr core::u32 kMaxTieBreakRank = 255u;

[[nodiscard]] io::Version ToVersion(bof3_mod_semver_t ver) noexcept {
    return io::Version{ver.major, ver.minor, ver.patch};
}

[[nodiscard]] bof3_status_t CheckDuplicateAndLegacy(const bof3_mod_descriptor_t* mods, core::usize mod_count,
                                                    core::u32 plan_flags, std::vector<core::u8>& active,
                                                    ankerl::unordered_dense::map<core::Str, core::u32>& id_to_idx,
                                                    bof3_mod_plan_problem_t& out_prob) {
    const bool prefer_zip = (plan_flags & BOF3_MOD_PLAN_FLAG_PREFER_CANONICAL_ZIP) != 0u;
    for (core::usize i = 0u; i < mod_count; ++i) {
        if (!codecs_abi::HeaderOk(&mods[i].header, sizeof(mods[i])) || !codecs_abi::ValidStrView(mods[i].id)) {
            return BOF3_STATUS_INVALID_ARGUMENT;
        }
        const core::Str key{codecs_abi::ToStrView(mods[i].id)};
        if (key.empty()) return BOF3_STATUS_INVALID_ARGUMENT;
        const auto it = id_to_idx.find(key);
        if (it == id_to_idx.end()) {
            id_to_idx.insert_or_assign(key, static_cast<core::u32>(i));
            continue;
        }
        const core::u32 prev = it->second;
        const bool prev_legacy = (mods[prev].flags & BOF3_MOD_FLAG_LEGACY_ARCHIVE) != 0u;
        const bool cur_legacy = (mods[i].flags & BOF3_MOD_FLAG_LEGACY_ARCHIVE) != 0u;
        if (prefer_zip && prev_legacy != cur_legacy) {
            if (prev_legacy) {
                active[prev] = 0u;
                it->second = static_cast<core::u32>(i);
            } else {
                active[i] = 0u;
            }
            continue;
        }
        out_prob = {BOF3_STATUS_CONFLICT, static_cast<core::u32>(i), kNoIndex, prev};
        return BOF3_STATUS_CONFLICT;
    }
    return BOF3_STATUS_OK;
}

void ApplyReplaces(const bof3_mod_descriptor_t* mods, core::usize mod_count,
                   const ankerl::unordered_dense::map<core::Str, core::u32>& id_to_idx, std::vector<core::u8>& active) {
    for (core::usize i = 0u; i < mod_count; ++i) {
        if (active[i] == 0u) continue;
        for (core::usize d = 0u; d < mods[i].dependency_count; ++d) {
            const bof3_mod_dep_t& dep = mods[i].dependencies[d];
            if (dep.kind != BOF3_MOD_DEP_REPLACES) continue;
            const auto it = id_to_idx.find(core::Str{codecs_abi::ToStrView(dep.target_id)});
            if (it != id_to_idx.end() && it->second != static_cast<core::u32>(i)) active[it->second] = 0u;
        }
    }
}

[[nodiscard]] bof3_status_t ValidateDepConstraints(const bof3_mod_descriptor_t* mods, core::usize mod_count,
                                                   const std::vector<core::u8>& active,
                                                   const ankerl::unordered_dense::map<core::Str, core::u32>& id_to_idx,
                                                   bof3_mod_plan_problem_t& out_prob) {
    for (core::usize i = 0u; i < mod_count; ++i) {
        if (active[i] == 0u) continue;
        if (mods[i].dependency_count > 0u && mods[i].dependencies == nullptr) return BOF3_STATUS_INVALID_ARGUMENT;
        for (core::usize d = 0u; d < mods[i].dependency_count; ++d) {
            const bof3_mod_dep_t& dep = mods[i].dependencies[d];
            if (!codecs_abi::HeaderOk(&dep.header, sizeof(dep)) || !codecs_abi::ValidStrView(dep.target_id)) {
                return BOF3_STATUS_INVALID_ARGUMENT;
            }
            const auto it = id_to_idx.find(core::Str{codecs_abi::ToStrView(dep.target_id)});
            const bool present = it != id_to_idx.end() && active[it->second] != 0u;
            if (dep.kind == BOF3_MOD_DEP_REQUIRED && !present) {
                out_prob = {BOF3_STATUS_NOT_FOUND, static_cast<core::u32>(i), static_cast<core::u32>(d), kNoIndex};
                return BOF3_STATUS_NOT_FOUND;
            }
            if (dep.kind == BOF3_MOD_DEP_INCOMPATIBLE && present) {
                out_prob = {BOF3_STATUS_CONFLICT, static_cast<core::u32>(i), static_cast<core::u32>(d), it->second};
                return BOF3_STATUS_CONFLICT;
            }
            if (!present || (dep.kind != BOF3_MOD_DEP_REQUIRED && dep.kind != BOF3_MOD_DEP_OPTIONAL)) continue;
            const io::Version target_ver = ToVersion(mods[it->second].version);
            if ((dep.has_min_version != 0u && target_ver < ToVersion(dep.min_version)) ||
                (dep.has_max_version != 0u && target_ver > ToVersion(dep.max_version))) {
                out_prob = {
                    BOF3_STATUS_VERSION_MISMATCH,
                    static_cast<core::u32>(i),
                    static_cast<core::u32>(d),
                    it->second,
                };
                return BOF3_STATUS_VERSION_MISMATCH;
            }
        }
    }
    return BOF3_STATUS_OK;
}

[[nodiscard]] std::vector<io::Package> BuildPackages(const bof3_mod_descriptor_t* mods, core::usize mod_count,
                                                     const std::vector<core::u8>& active) {
    std::vector<io::Package> pkgs;
    pkgs.reserve(mod_count);
    for (core::usize i = 0u; i < mod_count; ++i) {
        if (active[i] == 0u) continue;
        io::Package pkg{};
        pkg.id.assign(codecs_abi::ToStrView(mods[i].id));
        pkg.version = ToVersion(mods[i].version);
        pkg.tie_break_rank = static_cast<core::u8>(std::min<core::u32>(mods[i].priority, kMaxTieBreakRank));
        for (core::usize d = 0u; d < mods[i].dependency_count; ++d) {
            const bof3_mod_dep_t& dep = mods[i].dependencies[d];
            const core::Str target{codecs_abi::ToStrView(dep.target_id)};
            if (dep.kind == BOF3_MOD_DEP_REQUIRED) {
                pkg.depends.push_back({target, dep.has_min_version != 0u ? ToVersion(dep.min_version) : io::Version{}});
            } else if (dep.kind == BOF3_MOD_DEP_OPTIONAL) {
                pkg.optional_depends.push_back(
                    {target, dep.has_min_version != 0u ? ToVersion(dep.min_version) : io::Version{}});
            } else if (dep.kind == BOF3_MOD_DEP_LOAD_AFTER) {
                pkg.after.push_back(target);
            } else if (dep.kind == BOF3_MOD_DEP_INCOMPATIBLE) {
                pkg.conflicts.push_back(target);
            } else if (dep.kind == BOF3_MOD_DEP_REPLACES) {
                pkg.replaces.push_back(target);
            }
        }
        pkgs.push_back(std::move(pkg));
    }
    return pkgs;
}

[[nodiscard]] bof3_status_t MapProblem(io::PackageProblem::Kind kind) noexcept {
    static constexpr std::pair<io::PackageProblem::Kind, bof3_status_t> kMap[] = {
        {io::PackageProblem::Kind::DuplicateId, BOF3_STATUS_CONFLICT},
        {io::PackageProblem::Kind::Conflict, BOF3_STATUS_CONFLICT},
        {io::PackageProblem::Kind::MissingDependency, BOF3_STATUS_NOT_FOUND},
        {io::PackageProblem::Kind::VersionTooOld, BOF3_STATUS_VERSION_MISMATCH},
        {io::PackageProblem::Kind::Cycle, BOF3_STATUS_CYCLE},
    };
    for (const auto& [src, dst] : kMap) {
        if (src == kind) return dst;
    }
    return BOF3_STATUS_INTERNAL_ERROR;
}

void WriteProblem(bof3_mod_plan_output_t& output, const bof3_mod_plan_problem_t& prob) noexcept {
    if (output.problem_count != nullptr) *output.problem_count = 1u;
    if (output.problems != nullptr && output.problem_capacity > 0u) output.problems[0] = prob;
}

} // namespace

extern "C" {

bof3_status_t BOF3_ABI_CALL bof3_mod_plan_resolve(const bof3_mod_plan_request_t* request,
                                                  bof3_mod_plan_output_t* output) {
    if (request == nullptr || output == nullptr || !codecs_abi::HeaderOk(&request->header, sizeof(*request)) ||
        !codecs_abi::HeaderOk(&output->header, sizeof(*output))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    if (request->mod_count > 0u && request->mods == nullptr) return BOF3_STATUS_INVALID_ARGUMENT;
    if (output->order_count != nullptr) *output->order_count = 0u;
    if (output->problem_count != nullptr) *output->problem_count = 0u;

    return codecs_abi::GuardStatus([&] -> bof3_status_t {
        std::vector<core::u8> active(request->mod_count, 1u);
        ankerl::unordered_dense::map<core::Str, core::u32> id_to_idx;
        id_to_idx.reserve(request->mod_count);
        bof3_mod_plan_problem_t prob{};

        if (const bof3_status_t st = CheckDuplicateAndLegacy(request->mods, request->mod_count, request->plan_flags,
                                                             active, id_to_idx, prob);
            st != BOF3_STATUS_OK) {
            WriteProblem(*output, prob);
            return st;
        }
        ApplyReplaces(request->mods, request->mod_count, id_to_idx, active);
        if (const bof3_status_t st = ValidateDepConstraints(request->mods, request->mod_count, active, id_to_idx, prob);
            st != BOF3_STATUS_OK) {
            WriteProblem(*output, prob);
            return st;
        }

        const auto pkgs = BuildPackages(request->mods, request->mod_count, active);
        const io::PackageOrder mode = (request->plan_flags & BOF3_MOD_PLAN_FLAG_BY_LEVEL) != 0u
                                          ? io::PackageOrder::ByLevel
                                          : io::PackageOrder::ByRequest;
        const auto planned = io::PlanPackages(pkgs, mode);
        if (!planned) {
            const bof3_status_t mapped = MapProblem(planned.error().what);
            const auto mod_it = id_to_idx.find(planned.error().package);
            const auto other_it = id_to_idx.find(planned.error().other);
            WriteProblem(*output, {
                                      mapped,
                                      mod_it == id_to_idx.end() ? kNoIndex : mod_it->second,
                                      kNoIndex,
                                      other_it == id_to_idx.end() ? kNoIndex : other_it->second,
                                  });
            return mapped;
        }

        if (output->order_count != nullptr) *output->order_count = planned->size();
        if (output->order == nullptr || output->order_capacity < planned->size()) {
            return BOF3_STATUS_BUFFER_TOO_SMALL;
        }
        for (core::usize i = 0u; i < planned->size(); ++i) {
            const auto it = id_to_idx.find((*planned)[i].id);
            output->order[i] = {it == id_to_idx.end() ? kNoIndex : it->second, (*planned)[i].level};
        }
        return BOF3_STATUS_OK;
    });
}

} // extern "C"
