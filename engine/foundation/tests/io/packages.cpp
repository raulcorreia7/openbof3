#include <foundation/io/packages.hpp>

#include <doctest/doctest.h>

namespace {
using namespace foundation::io;
using kind = package_problem::kind;

bool fails(const std::vector<package>& packages, const package_problem& wanted) {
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
    CHECK((plan && *plan == wanted));
    CHECK((plan_packages({}) == std::vector<planned_package>{}));
    const std::vector<package> loose{{"b", {}, {}, {"a"}, {}}, {"a", {}, {}, {}, {}}};
    const std::vector<planned_package> loose_plan{{"a", 0}, {"b", 1}};
    const auto ordered = plan_packages(loose);
    CHECK((ordered && *ordered == loose_plan));
}

void test_problems() {
    CHECK(fails({{"a", {}, {}, {}, {}}, {"a", {}, {}, {}, {}}}, {kind::duplicate_id, "a", ""}));
    // Input order never changes which problem is reported.
    const package a{"a", {}, {}, {}, {}};
    const package z{"z", {}, {}, {}, {}};
    CHECK((fails({z, z, a, a}, {kind::duplicate_id, "a", ""}) && fails({a, a, z, z}, {kind::duplicate_id, "a", ""})));
    const std::vector<package> phased{
        {"z", {}, {{"gone", {}}}, {}, {}}, {"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}};
    CHECK(fails(phased, {kind::missing_dependency, "z", "gone"})); // dependency checks come before cycles
    CHECK(fails({{"a", {}, {{"b", {}}}, {}, {}}}, {kind::missing_dependency, "a", "b"}));
    CHECK(fails({{"a", {}, {{"b", {1, 3, 0}}}, {}, {}}, {"b", {1, 2, 9}, {}, {}, {}}},
                {kind::version_too_old, "a", "b"}));
    CHECK(plan_packages({{"a", {}, {{"b", {1, 2, 9}}}, {}, {}}, {"b", {1, 2, 9}, {}, {}, {}}}).has_value());
    CHECK(fails({{"a", {}, {}, {}, {"b"}}, {"b", {}, {}, {}, {}}}, {kind::conflict, "a", "b"}));
    CHECK(fails({{"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}}, {kind::cycle, "a", ""}));
}
void test_request_order() {
    // Independent packages follow caller request order under by_request while default by_level sorts by (level, id).
    const std::vector<package> indep{{"zeta", {}, {}, {}, {}}, {"alpha", {}, {}, {}, {}}};
    CHECK((plan_packages(indep) == std::vector<planned_package>{{"alpha", 0}, {"zeta", 0}}));
    CHECK((plan_packages(indep, package_order::by_request) == std::vector<planned_package>{{"zeta", 0}, {"alpha", 0}}));

    // Cross-depth independent packs keep caller order (level-1 labels stays after level-2 quick_plus).
    const std::vector<package> cross_depth{
        {"base", {1, 0, 0}, {}, {}, {}},
        {"quick", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
        {"quick_plus", {1, 0, 0}, {{"base", {1, 0, 0}}, {"quick", {1, 0, 0}}}, {}, {}},
        {"labels", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
    };
    const std::vector<planned_package> want_level{{"base", 0}, {"labels", 1}, {"quick", 1}, {"quick_plus", 2}};
    const std::vector<planned_package> want_request{{"base", 0}, {"quick", 1}, {"quick_plus", 2}, {"labels", 1}};
    CHECK((plan_packages(cross_depth) == want_level));
    CHECK((plan_packages(cross_depth, package_order::by_request) == want_request));

    // Transitive / implicit dependency chain pulls predecessors in ahead of dependent while preserving later packs.
    const std::vector<package> chain{
        {"base", {1, 0, 0}, {}, {}, {}},
        {"c", {1, 0, 0}, {{"b", {1, 0, 0}}}, {}, {}},
        {"indep", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
        {"a", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
        {"b", {1, 0, 0}, {{"a", {1, 0, 0}}}, {}, {}},
    };
    const std::vector<planned_package> want_chain{{"base", 0}, {"a", 1}, {"b", 2}, {"c", 3}, {"indep", 1}};
    CHECK((plan_packages(chain, package_order::by_request) == want_chain));

    // Diamond dependencies follow caller order of predecessors regardless of manifest list order.
    const std::vector<package> diamond{
        {"top", {}, {{"z", {}}, {"y", {}}}, {}, {}},
        {"y", {}, {}, {}, {}},
        {"z", {}, {}, {}, {}},
    };
    const std::vector<planned_package> want_diamond{{"y", 0}, {"z", 0}, {"top", 1}};
    CHECK((plan_packages(diamond, package_order::by_request) == want_diamond));

    // load_after (including chained after + absent target) overrides caller order.
    const std::vector<package> after_chain{
        {"base", {}, {}, {}, {}},
        {"final", {}, {{"base", {}}}, {"mid", "absent"}, {}},
        {"mid", {}, {{"base", {}}}, {"early"}, {}},
        {"early", {}, {{"base", {}}}, {}, {}},
    };
    const std::vector<planned_package> want_after{{"base", 0}, {"early", 1}, {"mid", 2}, {"final", 3}};
    CHECK((plan_packages(after_chain, package_order::by_request) == want_after));

    // Validation problems remain identical under by_request.
    CHECK(plan_packages({{"z", {}, {}, {}, {}}, {"z", {}, {}, {}, {}}, {"a", {}, {}, {}, {}}, {"a", {}, {}, {}, {}}},
                        package_order::by_request) == std::unexpected(package_problem{kind::duplicate_id, "a", ""}));
    CHECK(plan_packages({{"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}}, package_order::by_request) ==
          std::unexpected(package_problem{kind::cycle, "a", ""}));
}
} // namespace

TEST_CASE("foundation_io_packages") {

    test_order();
    test_problems();
    test_request_order();
}
