#include <engine/core/vfs/packages.hpp>

#include <doctest/doctest.h>

namespace {
using namespace io;
using kind = PackageProblem::Kind;

bool Fails(const std::vector<Package>& packages, const PackageProblem& wanted) {
    return PlanPackages(packages) == std::unexpected(wanted);
}

void TestOrder() {
    const std::vector<Package> packages{
        {"fixes", {1, 2, 0}, {}, {}, {}},
        {"voices", {1, 0, 0}, {{"fixes", {1, 1, 0}}}, {}, {}},
        {"hd", {2, 0, 0}, {}, {}, {}},
        {"remix", {1, 0, 0}, {{"voices", {}}}, {"hd", "absent"}, {}},
    };
    const auto plan = PlanPackages(packages);
    const std::vector<PlannedPackage> wanted{{"fixes", 0}, {"hd", 0}, {"voices", 1}, {"remix", 2}};
    CHECK((plan && *plan == wanted));
    CHECK((PlanPackages({}) == std::vector<PlannedPackage>{}));
    const std::vector<Package> loose{{"b", {}, {}, {"a"}, {}}, {"a", {}, {}, {}, {}}};
    const std::vector<PlannedPackage> loose_plan{{"a", 0}, {"b", 1}};
    const auto ordered = PlanPackages(loose);
    CHECK((ordered && *ordered == loose_plan));
}

void TestProblems() {
    CHECK(Fails({{"a", {}, {}, {}, {}}, {"a", {}, {}, {}, {}}}, {kind::DuplicateId, "a", ""}));
    // Input order never changes which problem is reported.
    const Package a{"a", {}, {}, {}, {}};
    const Package z{"z", {}, {}, {}, {}};
    CHECK((Fails({z, z, a, a}, {kind::DuplicateId, "a", ""}) && Fails({a, a, z, z}, {kind::DuplicateId, "a", ""})));
    const std::vector<Package> phased{
        {"z", {}, {{"gone", {}}}, {}, {}}, {"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}};
    CHECK(Fails(phased, {kind::MissingDependency, "z", "gone"})); // dependency checks come before cycles
    CHECK(Fails({{"a", {}, {{"b", {}}}, {}, {}}}, {kind::MissingDependency, "a", "b"}));
    CHECK(
        Fails({{"a", {}, {{"b", {1, 3, 0}}}, {}, {}}, {"b", {1, 2, 9}, {}, {}, {}}}, {kind::VersionTooOld, "a", "b"}));
    CHECK(PlanPackages({{"a", {}, {{"b", {1, 2, 9}}}, {}, {}}, {"b", {1, 2, 9}, {}, {}, {}}}).has_value());
    CHECK(Fails({{"a", {}, {}, {}, {"b"}}, {"b", {}, {}, {}, {}}}, {kind::Conflict, "a", "b"}));
    CHECK(Fails({{"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}}, {kind::Cycle, "a", ""}));
}
void TestRequestOrder() {
    // Independent packages follow caller request order under by_request while default by_level sorts by (level, id).
    const std::vector<Package> indep{{"zeta", {}, {}, {}, {}}, {"alpha", {}, {}, {}, {}}};
    CHECK((PlanPackages(indep) == std::vector<PlannedPackage>{{"alpha", 0}, {"zeta", 0}}));
    CHECK((PlanPackages(indep, PackageOrder::ByRequest) == std::vector<PlannedPackage>{{"zeta", 0}, {"alpha", 0}}));

    // Cross-depth independent packs keep caller order (level-1 labels stays after level-2 quick_plus).
    const std::vector<Package> cross_depth{
        {"base", {1, 0, 0}, {}, {}, {}},
        {"quick", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
        {"quick_plus", {1, 0, 0}, {{"base", {1, 0, 0}}, {"quick", {1, 0, 0}}}, {}, {}},
        {"labels", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
    };
    const std::vector<PlannedPackage> want_level{{"base", 0}, {"labels", 1}, {"quick", 1}, {"quick_plus", 2}};
    const std::vector<PlannedPackage> want_request{{"base", 0}, {"quick", 1}, {"quick_plus", 2}, {"labels", 1}};
    CHECK((PlanPackages(cross_depth) == want_level));
    CHECK((PlanPackages(cross_depth, PackageOrder::ByRequest) == want_request));

    // Transitive / implicit dependency chain pulls predecessors in ahead of dependent while preserving later packs.
    const std::vector<Package> chain{
        {"base", {1, 0, 0}, {}, {}, {}},
        {"c", {1, 0, 0}, {{"b", {1, 0, 0}}}, {}, {}},
        {"indep", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
        {"a", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
        {"b", {1, 0, 0}, {{"a", {1, 0, 0}}}, {}, {}},
    };
    const std::vector<PlannedPackage> want_chain{{"base", 0}, {"a", 1}, {"b", 2}, {"c", 3}, {"indep", 1}};
    CHECK((PlanPackages(chain, PackageOrder::ByRequest) == want_chain));

    // Diamond dependencies follow caller order of predecessors regardless of manifest list order.
    const std::vector<Package> diamond{
        {"top", {}, {{"z", {}}, {"y", {}}}, {}, {}},
        {"y", {}, {}, {}, {}},
        {"z", {}, {}, {}, {}},
    };
    const std::vector<PlannedPackage> want_diamond{{"y", 0}, {"z", 0}, {"top", 1}};
    CHECK((PlanPackages(diamond, PackageOrder::ByRequest) == want_diamond));

    // load_after (including chained after + absent target) overrides caller order.
    const std::vector<Package> after_chain{
        {"base", {}, {}, {}, {}},
        {"final", {}, {{"base", {}}}, {"mid", "absent"}, {}},
        {"mid", {}, {{"base", {}}}, {"early"}, {}},
        {"early", {}, {{"base", {}}}, {}, {}},
    };
    const std::vector<PlannedPackage> want_after{{"base", 0}, {"early", 1}, {"mid", 2}, {"final", 3}};
    CHECK((PlanPackages(after_chain, PackageOrder::ByRequest) == want_after));

    // Validation problems remain identical under by_request.
    CHECK(PlanPackages({{"z", {}, {}, {}, {}}, {"z", {}, {}, {}, {}}, {"a", {}, {}, {}, {}}, {"a", {}, {}, {}, {}}},
                       PackageOrder::ByRequest) == std::unexpected(PackageProblem{kind::DuplicateId, "a", ""}));
    CHECK(PlanPackages({{"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}}, PackageOrder::ByRequest) ==
          std::unexpected(PackageProblem{kind::Cycle, "a", ""}));
}
} // namespace

TEST_CASE("foundation_io_packages") {

    TestOrder();
    TestProblems();
    TestRequestOrder();
}
