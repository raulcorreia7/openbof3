#include <foundation/io/packages.hpp>

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string_view>

namespace foundation::io {
namespace {

using problem = std::unexpected<package_problem>;

class planner {
public:
    explicit planner(const std::vector<package>& packages) : packages_(packages) {}

    std::expected<std::vector<planned_package>, package_problem> run(package_order order) {
        std::set<std::string_view> duplicates;
        for (std::size_t i = 0; i < packages_.size(); ++i) {
            const auto& p = packages_[i];
            if (!by_id_.emplace(p.id, i).second) duplicates.insert(p.id);
        }
        if (!duplicates.empty())
            return problem({package_problem::kind::duplicate_id, std::string(*duplicates.begin()), {}});
        for (const auto& [id, index] : by_id_)
            if (auto checked = check(packages_[index]); !checked) return std::unexpected(checked.error());

        std::vector<planned_package> plan;
        plan.reserve(packages_.size());
        for (const auto& [id, index] : by_id_) {
            const auto level = level_of(packages_[index]);
            if (!level) return std::unexpected(level.error());
            if (order == package_order::by_level) plan.push_back({id, *level});
        }
        if (order == package_order::by_level) {
            std::ranges::sort(plan, {},
                              [](const planned_package& p) { return std::pair(p.level, std::string_view(p.id)); });
            return plan;
        }

        std::vector<bool> emitted(packages_.size(), false);
        for (std::size_t i = 0; i < packages_.size(); ++i) emit_by_request(i, emitted, plan);
        return plan;
    }

private:
    // Validate in ID order first so choosing an override order never changes the reported problem.
    void emit_by_request(std::size_t idx, std::vector<bool>& emitted, std::vector<planned_package>& plan) const {
        if (emitted[idx]) return;
        const package& p = packages_[idx];
        std::vector<std::size_t> predecessors;
        predecessors.reserve(p.depends.size() + p.after.size());
        const auto add_predecessor = [&](const std::string& id) {
            if (const auto found = by_id_.find(id); found != by_id_.end()) predecessors.push_back(found->second);
        };
        for (const auto& need : p.depends) add_predecessor(need.id);
        for (const auto& id : p.after) add_predecessor(id);
        std::ranges::sort(predecessors);
        for (const std::size_t pred : predecessors) emit_by_request(pred, emitted, plan);
        emitted[idx] = true;
        plan.push_back({p.id, *levels_.at(p.id)});
    }

    std::expected<void, package_problem> check(const package& p) const {
        for (const auto& need : p.depends) {
            const auto found = by_id_.find(need.id);
            if (found == by_id_.end()) return problem({package_problem::kind::missing_dependency, p.id, need.id});
            if (packages_[found->second].version < need.minimum)
                return problem({package_problem::kind::version_too_old, p.id, need.id});
        }
        for (const auto& other : p.conflicts)
            if (by_id_.contains(other)) return problem({package_problem::kind::conflict, p.id, other});
        return {};
    }

    std::expected<std::uint32_t, package_problem> level_of(const package& p) {
        if (const auto known = levels_.find(p.id); known != levels_.end()) {
            if (!known->second) return problem({package_problem::kind::cycle, p.id, {}});
            return *known->second;
        }
        levels_[p.id] = std::nullopt; // on the current path

        std::uint32_t level = 0;
        const auto follow = [&](const std::string& id) -> std::expected<void, package_problem> {
            const auto found = by_id_.find(id);
            if (found == by_id_.end()) return {}; // an absent after entry imposes nothing
            const auto below = level_of(packages_[found->second]);
            if (!below) return std::unexpected(below.error());
            level = std::max(level, *below + 1);
            return {};
        };
        for (const auto& need : p.depends)
            if (auto followed = follow(need.id); !followed) return std::unexpected(followed.error());
        for (const auto& id : p.after)
            if (auto followed = follow(id); !followed) return std::unexpected(followed.error());

        levels_[p.id] = level;
        return level;
    }

    const std::vector<package>& packages_;
    std::map<std::string, std::size_t, std::less<>> by_id_;
    std::map<std::string, std::optional<std::uint32_t>, std::less<>> levels_;
};

} // namespace

std::expected<std::vector<planned_package>, package_problem> plan_packages(const std::vector<package>& packages,
                                                                           package_order order) {
    return planner(packages).run(order);
}

} // namespace foundation::io
