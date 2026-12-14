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

    std::expected<std::vector<planned_package>, package_problem> run() {
        std::set<std::string_view> duplicates;
        for (const auto& p : packages_)
            if (!by_id_.emplace(p.id, &p).second) duplicates.insert(p.id);
        if (!duplicates.empty()) return problem({package_problem::kind::duplicate_id, std::string(*duplicates.begin()), {}});
        for (const auto& [id, p] : by_id_)
            if (auto checked = check(*p); !checked) return std::unexpected(checked.error());

        std::vector<planned_package> plan;
        for (const auto& [id, p] : by_id_) {
            const auto level = level_of(*p);
            if (!level) return std::unexpected(level.error());
            plan.push_back({id, *level});
        }
        std::ranges::sort(plan, {}, [](const planned_package& p) { return std::pair(p.level, std::string_view(p.id)); });
        return plan;
    }

private:
    std::expected<void, package_problem> check(const package& p) const {
        for (const auto& need : p.depends) {
            const auto found = by_id_.find(need.id);
            if (found == by_id_.end()) return problem({package_problem::kind::missing_dependency, p.id, need.id});
            if (found->second->version < need.minimum) return problem({package_problem::kind::version_too_old, p.id, need.id});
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
            const auto below = level_of(*found->second);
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
    std::map<std::string, const package*, std::less<>> by_id_;
    std::map<std::string, std::optional<std::uint32_t>, std::less<>> levels_;
};

}

std::expected<std::vector<planned_package>, package_problem> plan_packages(const std::vector<package>& packages) {
    return planner(packages).run();
}

}
