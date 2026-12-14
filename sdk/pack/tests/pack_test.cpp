#include <openbof3/sdk/game_api.hpp>
#include <openbof3/sdk/pack.hpp>
#include <openbof3/sdk/render.hpp>

#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace openbof3::sdk;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

PackManifest must_parse(StrView toml_text) {
    auto res = parse_pack_manifest(toml_text);
    if (!res) {
        throw std::runtime_error("unexpected parse failure: " + res.error().message);
    }
    return std::move(*res);
}

void test_topological_load_order() {
    const PackManifest base = must_parse(R"toml(
[pack]
id = "base_game"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "base"
)toml");

    const PackManifest dlc_b = must_parse(R"toml(
[pack]
id = "dlc_beta"
version = "1.2.0"
sdk_api_version = "1.0.0"
kind = "dlc"

[dependencies]
base_game = "1.0.0"
)toml");

    const PackManifest dlc_a = must_parse(R"toml(
[pack]
id = "dlc_alpha"
version = "1.1.0"
sdk_api_version = "1.0.0"
kind = "dlc"

[dependencies]
base_game = "1.0.0"
)toml");

    const PackManifest mod = must_parse(R"toml(
[pack]
id = "community_mod"
version = "0.5.0"
sdk_api_version = "1.1.0"
kind = "mod"
load_after = ["dlc_alpha", "dlc_beta"]

[dependencies]
base_game = "1.0.0"
)toml");

    // Deliberately pass out-of-order to verify deterministic topological ordering.
    const std::vector<PackManifest> packs{mod, dlc_b, base, dlc_a};
    auto plan = resolve_pack_load_order(packs, foundation::io::version{1, 2, 0});
    check(plan.has_value(), "expected valid PackPlan");
    check(plan->replaced_ids.empty(), "no packs should be replaced");
    check(plan->order.size() == 4u, "expected 4 planned packs");

    check(plan->order[0].id == "base_game" && plan->order[0].priority_level == 0u, "base_game must be level 0");
    check(plan->order[1].id == "dlc_alpha" && plan->order[1].priority_level == 1u, "dlc_alpha must be level 1 first");
    check(plan->order[2].id == "dlc_beta" && plan->order[2].priority_level == 1u, "dlc_beta must be level 1 second");
    check(plan->order[3].id == "community_mod" && plan->order[3].priority_level == 2u, "community_mod must be level 2");
}

void test_total_conversion_replaces_base() {
    const PackManifest base = must_parse(R"toml(
[pack]
id = "base_game"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "base"
)toml");

    const PackManifest tc = must_parse(R"toml(
[pack]
id = "new_world_tc"
version = "2.0.0"
sdk_api_version = "1.0.0"
kind = "total_conversion"
replaces = ["base_game"]
)toml");

    const std::vector<PackManifest> packs{base, tc};
    auto plan = resolve_pack_load_order(packs, foundation::io::version{1, 0, 0});
    check(plan.has_value(), "total_conversion plan failed");
    check(plan->order.size() == 1u && plan->order[0].id == "new_world_tc", "only TC should remain in plan");
    check(plan->order[0].kind == PackKind::TotalConversion, "TC kind mismatch");
    check(plan->replaced_ids.size() == 1u && plan->replaced_ids[0] == "base_game",
          "base_game should be recorded as replaced");
}

void test_incompatible_sdk_api_rejected() {
    const PackManifest future_major = must_parse(R"toml(
[pack]
id = "future_major_mod"
version = "1.0.0"
sdk_api_version = "2.0.0"
kind = "mod"
)toml");

    const PackManifest future_minor = must_parse(R"toml(
[pack]
id = "future_minor_mod"
version = "1.0.0"
sdk_api_version = "1.3.0"
kind = "mod"
)toml");

    const std::vector<PackManifest> p1{future_major};
    auto r1 = resolve_pack_load_order(p1, foundation::io::version{1, 2, 0});
    check(!r1.has_value() && r1.error().kind == PackProblemKind::IncompatibleSdkApi,
          "major sdk_api_version mismatch not rejected");

    const std::vector<PackManifest> p2{future_minor};
    auto r2 = resolve_pack_load_order(p2, foundation::io::version{1, 2, 0});
    check(!r2.has_value() && r2.error().kind == PackProblemKind::IncompatibleSdkApi,
          "minor sdk_api_version > current not rejected");
}

void test_conflicts_and_cycles_rejected() {
    const PackManifest mod_a = must_parse(R"toml(
[pack]
id = "mod_a"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "mod"
conflicts = ["mod_b"]
)toml");

    const PackManifest mod_b = must_parse(R"toml(
[pack]
id = "mod_b"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "mod"
)toml");

    const std::vector<PackManifest> conflict_packs{mod_a, mod_b};
    auto conflict_res = resolve_pack_load_order(conflict_packs, foundation::io::version{1, 0, 0});
    check(!conflict_res.has_value() && conflict_res.error().kind == PackProblemKind::Conflict,
          "declared conflict not rejected");

    const PackManifest cyc_a = must_parse(R"toml(
[pack]
id = "cyc_a"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "mod"

[dependencies]
cyc_b = "1.0.0"
)toml");

    const PackManifest cyc_b = must_parse(R"toml(
[pack]
id = "cyc_b"
version = "1.0.0"
sdk_api_version = "1.0.0"
kind = "mod"

[dependencies]
cyc_a = "1.0.0"
)toml");

    const std::vector<PackManifest> cycle_packs{cyc_a, cyc_b};
    auto cycle_res = resolve_pack_load_order(cycle_packs, foundation::io::version{1, 0, 0});
    check(!cycle_res.has_value() && cycle_res.error().kind == PackProblemKind::Cycle, "dependency cycle not rejected");
}

} // namespace

int main() {
    try {
        test_topological_load_order();
        test_total_conversion_replaces_base();
        test_incompatible_sdk_api_rejected();
        test_conflicts_and_cycles_rejected();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
