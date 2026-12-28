#include <engine/core/vfs/packages.hpp>

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <tuple>

namespace io {
namespace internal {

using ProblemErr = std::unexpected<PackageProblem>;

class PackagePlanner {
public:
    explicit PackagePlanner(const std::vector<Package>& packages) : m_packages(packages) {}

    [[nodiscard]] std::expected<std::vector<PlannedPackage>, PackageProblem>
    Run(PackageOrder order, std::vector<std::string>* replaced_ids) {
        std::set<std::string> dropped;
        const std::vector<core::usize> active = CollectActiveIndices(dropped);
        if (auto dup = IndexActivePackages(active); !dup) return std::unexpected(dup.error());
        for (const auto& [id, index] : m_by_id) {
            if (auto checked = CheckPackage(m_packages[index]); !checked) {
                return std::unexpected(checked.error());
            }
        }
        if (auto leveled = ComputeAllLevels(); !leveled) return std::unexpected(leveled.error());

        std::vector<PlannedPackage> plan = order == PackageOrder::ByLevel ? EmitByLevel() : EmitAllByRequest(active);
        if (replaced_ids != nullptr) {
            replaced_ids->assign(dropped.begin(), dropped.end());
        }
        return plan;
    }

private:
    [[nodiscard]] std::vector<core::usize> CollectActiveIndices(std::set<std::string>& dropped) const {
        std::set<std::string_view> replaced_targets;
        for (const Package& p : m_packages) {
            for (const std::string& rep : p.replaces) {
                if (!rep.empty() && rep != p.id) replaced_targets.insert(rep);
            }
        }
        std::vector<core::usize> active;
        active.reserve(m_packages.size());
        for (core::usize i = 0u; i < m_packages.size(); ++i) {
            if (replaced_targets.contains(m_packages[i].id)) {
                dropped.insert(m_packages[i].id);
            } else {
                active.push_back(i);
            }
        }
        return active;
    }

    [[nodiscard]] std::expected<void, PackageProblem> IndexActivePackages(const std::vector<core::usize>& active) {
        std::set<std::string_view> duplicates;
        for (core::usize pos = 0u; pos < active.size(); ++pos) {
            const core::usize idx = active[pos];
            const Package& p = m_packages[idx];
            if (!m_by_id.emplace(p.id, idx).second) {
                duplicates.insert(p.id);
            } else {
                m_active_pos.emplace(idx, pos);
            }
        }
        if (!duplicates.empty()) {
            return ProblemErr({PackageProblem::Kind::DuplicateId, std::string(*duplicates.begin()), {}});
        }
        return {};
    }

    [[nodiscard]] std::expected<void, PackageProblem> ComputeAllLevels() {
        for (const auto& [id, index] : m_by_id) {
            if (auto level = LevelOf(m_packages[index]); !level) {
                return std::unexpected(level.error());
            }
        }
        return {};
    }

    [[nodiscard]] std::vector<PlannedPackage> EmitByLevel() const {
        struct RankedEntry {
            core::u32 level = 0u;
            core::u8 tie_break_rank = 0u;
            std::string_view id{};
        };
        std::vector<RankedEntry> ranked;
        ranked.reserve(m_by_id.size());
        for (const auto& [id, index] : m_by_id) {
            ranked.push_back(RankedEntry{*m_levels.at(id), m_packages[index].tie_break_rank, id});
        }
        std::ranges::sort(ranked, {}, [](const RankedEntry& e) { return std::tuple(e.level, e.tie_break_rank, e.id); });
        std::vector<PlannedPackage> plan;
        plan.reserve(ranked.size());
        for (const RankedEntry& e : ranked) {
            plan.push_back(PlannedPackage{std::string(e.id), e.level});
        }
        return plan;
    }

    [[nodiscard]] std::vector<PlannedPackage> EmitAllByRequest(const std::vector<core::usize>& active) const {
        std::vector<PlannedPackage> plan;
        plan.reserve(active.size());
        std::vector<bool> emitted(active.size(), false);
        for (core::usize pos = 0u; pos < active.size(); ++pos) {
            EmitByRequest(pos, active, emitted, plan);
        }
        return plan;
    }

    // Validate in ID order first so choosing an override order never changes the reported problem.
    void EmitByRequest(core::usize active_pos, const std::vector<core::usize>& active, std::vector<bool>& emitted,
                       std::vector<PlannedPackage>& plan) const {
        if (emitted[active_pos]) return;
        const Package& p = m_packages[active[active_pos]];
        std::vector<core::usize> predecessors;
        predecessors.reserve(p.depends.size() + p.optional_depends.size() + p.after.size());
        const auto add_predecessor = [&](const std::string& id) {
            if (const auto found = m_by_id.find(id); found != m_by_id.end()) {
                predecessors.push_back(m_active_pos.at(found->second));
            }
        };
        for (const auto& need : p.depends) add_predecessor(need.id);
        for (const auto& opt : p.optional_depends) add_predecessor(opt.id);
        for (const auto& id : p.after) add_predecessor(id);
        std::ranges::sort(predecessors);
        for (const core::usize pred : predecessors) {
            EmitByRequest(pred, active, emitted, plan);
        }
        emitted[active_pos] = true;
        plan.push_back({p.id, *m_levels.at(p.id)});
    }

    [[nodiscard]] std::expected<void, PackageProblem> CheckPackage(const Package& p) const {
        for (const auto& need : p.depends) {
            const auto found = m_by_id.find(need.id);
            if (found == m_by_id.end()) {
                return ProblemErr({PackageProblem::Kind::MissingDependency, p.id, need.id});
            }
            if (m_packages[found->second].version < need.minimum) {
                return ProblemErr({PackageProblem::Kind::VersionTooOld, p.id, need.id});
            }
        }
        for (const auto& opt : p.optional_depends) {
            const auto found = m_by_id.find(opt.id);
            if (found != m_by_id.end() && m_packages[found->second].version < opt.minimum) {
                return ProblemErr({PackageProblem::Kind::VersionTooOld, p.id, opt.id});
            }
        }
        for (const auto& other : p.conflicts) {
            if (m_by_id.contains(other)) {
                return ProblemErr({PackageProblem::Kind::Conflict, p.id, other});
            }
        }
        return {};
    }

    [[nodiscard]] std::expected<core::u32, PackageProblem> LevelOf(const Package& p) {
        if (const auto known = m_levels.find(p.id); known != m_levels.end()) {
            if (!known->second) return ProblemErr({PackageProblem::Kind::Cycle, p.id, {}});
            return *known->second;
        }
        m_levels[p.id] = std::nullopt; // on the current path

        core::u32 level = 0u;
        const auto follow = [&](const std::string& id) -> std::expected<void, PackageProblem> {
            const auto found = m_by_id.find(id);
            if (found == m_by_id.end()) return {}; // an absent optional/after entry imposes nothing
            const auto below = LevelOf(m_packages[found->second]);
            if (!below) return std::unexpected(below.error());
            level = std::max(level, *below + 1u);
            return {};
        };
        for (const auto& need : p.depends) {
            if (auto followed = follow(need.id); !followed) return std::unexpected(followed.error());
        }
        for (const auto& opt : p.optional_depends) {
            if (auto followed = follow(opt.id); !followed) return std::unexpected(followed.error());
        }
        for (const auto& id : p.after) {
            if (auto followed = follow(id); !followed) return std::unexpected(followed.error());
        }

        m_levels[p.id] = level;
        return level;
    }

    const std::vector<Package>& m_packages;
    std::map<std::string, core::usize, std::less<>> m_by_id;
    std::map<core::usize, core::usize> m_active_pos;
    std::map<std::string, std::optional<core::u32>, std::less<>> m_levels;
};

} // namespace internal

std::expected<std::vector<PlannedPackage>, PackageProblem>
PlanPackages(const std::vector<Package>& packages, PackageOrder order, std::vector<std::string>* replaced_ids) {
    return internal::PackagePlanner(packages).Run(order, replaced_ids);
}

} // namespace io
