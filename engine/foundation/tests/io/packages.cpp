#include <foundation/io/packages.hpp>

#include "../check.hpp"

namespace {
using namespace foundation::io;
using kind = package_problem::kind;

bool fails(const std::vector<package>& packages, package_problem wanted) {
    return plan_packages(packages) == std::unexpected(wanted);
}

void test_order() {
    const std::vector<package> packages{
        {"fixes", {1, 2, 0}, {}, {}, {}},
        {"voices", {1, 0, 0}, {{"fixes", {1, 1, 0}}}, {}, {}},
        {"hd", {2, 0, 0}, {}, {}, {}},
        {"remix", {1, 0, 0}, {{"voices", {}}}, {"hd", "absent"}, {}},
    };
    const auto plan = plan_packages(packages);
    const std::vector<planned_package> wanted{{"fixes", 0}, {"hd", 0}, {"voices", 1}, {"remix", 2}};
    CHECK(plan && *plan == wanted);
    CHECK((plan_packages({}) == std::vector<planned_package>{}));
    const std::vector<package> loose{{"b", {}, {}, {"a"}, {}}, {"a", {}, {}, {}, {}}};
    const std::vector<planned_package> loose_plan{{"a", 0}, {"b", 1}};
    const auto ordered = plan_packages(loose);
    CHECK(ordered && *ordered == loose_plan);
}

void test_problems() {
    CHECK(fails({{"a", {}, {}, {}, {}}, {"a", {}, {}, {}, {}}}, {kind::duplicate_id, "a", ""}));
    // Input order never changes which problem is reported.
    const package a{"a", {}, {}, {}, {}}, z{"z", {}, {}, {}, {}};
    CHECK(fails({z, z, a, a}, {kind::duplicate_id, "a", ""}) && fails({a, a, z, z}, {kind::duplicate_id, "a", ""}));
    const std::vector<package> phased{{"z", {}, {{"gone", {}}}, {}, {}}, {"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}};
    CHECK(fails(phased, {kind::missing_dependency, "z", "gone"})); // dependency checks come before cycles
    CHECK(fails({{"a", {}, {{"b", {}}}, {}, {}}}, {kind::missing_dependency, "a", "b"}));
    CHECK(fails({{"a", {}, {{"b", {1, 3, 0}}}, {}, {}}, {"b", {1, 2, 9}, {}, {}, {}}}, {kind::version_too_old, "a", "b"}));
    CHECK(plan_packages({{"a", {}, {{"b", {1, 2, 9}}}, {}, {}}, {"b", {1, 2, 9}, {}, {}, {}}}).has_value());
    CHECK(fails({{"a", {}, {}, {}, {"b"}}, {"b", {}, {}, {}, {}}}, {kind::conflict, "a", "b"}));
    CHECK(fails({{"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}}, {kind::cycle, "a", ""}));
}
}

int main() {
    test_order();
    test_problems();
    return test::failures == 0 ? 0 : 1;
}
