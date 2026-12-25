#include <engine/core/vfs/packages.hpp>

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string_view>

using namespace core;

namespace io {
namespace {

using problem = std::unexpected<PackageProblem>;

class Planner {
public:
    explicit Planner(const std::vector<Package>& packages) : m_packages(packages) {}

    std::expected<std::vector<PlannedPackage>, PackageProblem> Run(PackageOrder order) {
        std::set<std::string_view> duplicates;
        for (usize i = 0; i < m_packages.size(); ++i) {
            const auto& p = m_packages[i];
            if (!m_by_id.emplace(p.id, i).second) duplicates.insert(p.id);
        }
        if (!duplicates.empty())
            return problem({PackageProblem::Kind::DuplicateId, std::string(*duplicates.begin()), {}});
        for (const auto& [id, index] : m_by_id)
            if (auto checked = Check(m_packages[index]); !checked) return std::unexpected(checked.error());

        std::vector<PlannedPackage> plan;
        plan.reserve(m_packages.size());
        for (const auto& [id, index] : m_by_id) {
            const auto level = LevelOf(m_packages[index]);
            if (!level) return std::unexpected(level.error());
            if (order == PackageOrder::ByLevel) plan.push_back({id, *level});
        }
        if (order == PackageOrder::ByLevel) {
            std::ranges::sort(plan, {},
                              [](const PlannedPackage& p) { return std::pair(p.level, std::string_view(p.id)); });
            return plan;
        }

        std::vector<bool> emitted(m_packages.size(), false);
        for (usize i = 0; i < m_packages.size(); ++i) EmitByRequest(i, emitted, plan);
        return plan;
    }

private:
    // Validate in ID order first so choosing an override order never changes the reported problem.
    void EmitByRequest(usize idx, std::vector<bool>& emitted, std::vector<PlannedPackage>& plan) const {
        if (emitted[idx]) return;
        const Package& p = m_packages[idx];
        std::vector<usize> predecessors;
        predecessors.reserve(p.depends.size() + p.after.size());
        const auto add_predecessor = [&](const std::string& id) {
            if (const auto found = m_by_id.find(id); found != m_by_id.end()) predecessors.push_back(found->second);
        };
        for (const auto& need : p.depends) add_predecessor(need.id);
        for (const auto& id : p.after) add_predecessor(id);
        std::ranges::sort(predecessors);
        for (const usize pred : predecessors) EmitByRequest(pred, emitted, plan);
        emitted[idx] = true;
        plan.push_back({p.id, *m_levels.at(p.id)});
    }

    std::expected<void, PackageProblem> Check(const Package& p) const {
        for (const auto& need : p.depends) {
            const auto found = m_by_id.find(need.id);
            if (found == m_by_id.end()) return problem({PackageProblem::Kind::MissingDependency, p.id, need.id});
            if (m_packages[found->second].version < need.minimum)
                return problem({PackageProblem::Kind::VersionTooOld, p.id, need.id});
        }
        for (const auto& other : p.conflicts)
            if (m_by_id.contains(other)) return problem({PackageProblem::Kind::Conflict, p.id, other});
        return {};
    }

    std::expected<u32, PackageProblem> LevelOf(const Package& p) {
        if (const auto known = m_levels.find(p.id); known != m_levels.end()) {
            if (!known->second) return problem({PackageProblem::Kind::Cycle, p.id, {}});
            return *known->second;
        }
        m_levels[p.id] = std::nullopt; // on the current path

        u32 level = 0;
        const auto follow = [&](const std::string& id) -> std::expected<void, PackageProblem> {
            const auto found = m_by_id.find(id);
            if (found == m_by_id.end()) return {}; // an absent after entry imposes nothing
            const auto below = LevelOf(m_packages[found->second]);
            if (!below) return std::unexpected(below.error());
            level = std::max(level, *below + 1);
            return {};
        };
        for (const auto& need : p.depends)
            if (auto followed = follow(need.id); !followed) return std::unexpected(followed.error());
        for (const auto& id : p.after)
            if (auto followed = follow(id); !followed) return std::unexpected(followed.error());

        m_levels[p.id] = level;
        return level;
    }

    const std::vector<Package>& m_packages;
    std::map<std::string, usize, std::less<>> m_by_id;
    std::map<std::string, std::optional<u32>, std::less<>> m_levels;
};

} // namespace

std::expected<std::vector<PlannedPackage>, PackageProblem> PlanPackages(const std::vector<Package>& packages,
                                                                        PackageOrder order) {
    return Planner(packages).Run(order);
}

} // namespace io
