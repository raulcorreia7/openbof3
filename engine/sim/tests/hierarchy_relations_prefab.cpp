#include <engine/sim/world.hpp>

#include <cmath>
#include <cstring>
#include <doctest/doctest.h>

namespace {

using namespace engine::sim;
using namespace engine::core::literals;

TEST_CASE("hierarchy_relations_prefab: test_hierarchy_and_transforms") {
    SimWorld world;
    auto& reg = world.registry();

    const entt::entity root = reg.create();
    const entt::entity mid = reg.create();
    const entt::entity leaf = reg.create();

    reg.emplace<Transform>(root, Transform{Vec3{10.0f, 0.0f, 0.0f}});
    reg.emplace<Transform>(mid, Transform{Vec3{0.0f, 5.0f, 0.0f}});
    reg.emplace<Transform>(leaf, Transform{Vec3{0.0f, 0.0f, 2.0f}});

    // Attach leaf->mid first, then mid->root to verify recursive depth updates
    REQUIRE_MESSAGE(attach_child(reg, leaf, mid), "attach leaf->mid failed");
    REQUIRE_MESSAGE(attach_child(reg, mid, root), "attach mid->root failed");
    REQUIRE_MESSAGE(reg.get<Parent>(mid).depth == 1u, "mid depth should be 1");
    REQUIRE_MESSAGE(reg.get<Parent>(leaf).depth == 2u, "leaf depth should be 2");

    // Cycle prevention & self-parent rejection
    REQUIRE_MESSAGE(!attach_child(reg, root, root), "self-parenting must fail");
    REQUIRE_MESSAGE(!attach_child(reg, root, leaf), "cycle root->leaf must fail");

    propagate_transforms(reg);

    const Vec4 leaf_pos = reg.get<WorldTransform>(leaf).matrix * Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    REQUIRE_MESSAGE((std::abs(leaf_pos.x - 10.0f) < 1e-4f && std::abs(leaf_pos.y - 5.0f) < 1e-4f &&
                     std::abs(leaf_pos.z - 2.0f) < 1e-4f),
                    "propagated leaf WorldTransform mismatch");

    // Subtree destroy removes mid and leaf, leaves root alive with count == 0
    destroy_subtree(reg, mid);
    REQUIRE_MESSAGE(reg.valid(root), "root should remain valid");
    REQUIRE_MESSAGE((!reg.valid(mid) && !reg.valid(leaf)), "subtree entities should be destroyed");
    REQUIRE_MESSAGE(reg.get<Children>(root).count == 0u, "root child count should be 0 after subtree destroy");
}

TEST_CASE("hierarchy_relations_prefab: test_relations_and_auto_cleanup") {
    SimWorld world;
    auto& reg = world.registry();
    auto& rel = world.relations();

    const entt::entity hero = reg.create();
    const entt::entity sword = reg.create();
    const entt::entity shield = reg.create();
    const entt::entity mentor = reg.create();
    const entt::entity foe1 = reg.create();
    const entt::entity foe2 = reg.create();

    constexpr StrId kEquippedIn = "EquippedIn"_id;
    constexpr StrId kApprenticeOf = "ApprenticeOf"_id;
    constexpr StrId kTargeting = "Targeting"_id;

    rel.set_exclusive(hero, kEquippedIn, sword, "right_hand"_id);
    rel.set_exclusive(hero, kEquippedIn, shield, "left_hand"_id);
    rel.set_exclusive(hero, kApprenticeOf, mentor);
    rel.add_multi(hero, kTargeting, foe1);
    rel.add_multi(hero, kTargeting, foe2);

    REQUIRE_MESSAGE(rel.get_exclusive(hero, kEquippedIn, "right_hand"_id) == sword, "right_hand link mismatch");
    REQUIRE_MESSAGE(rel.get_exclusive(hero, kEquippedIn, "left_hand"_id) == shield, "left_hand link mismatch");
    REQUIRE_MESSAGE(rel.get_exclusive(hero, kApprenticeOf) == mentor, "ApprenticeOf link mismatch");
    REQUIRE_MESSAGE(rel.get_multi(hero, kTargeting).size() == 2u, "Targeting multi-link count mismatch");
    REQUIRE_MESSAGE(rel.sources_for_exclusive(mentor, kApprenticeOf).size() == 1u, "reverse exclusive lookup mismatch");
    REQUIRE_MESSAGE(rel.sources_for_multi(foe1, kTargeting).size() == 1u, "reverse multi lookup mismatch");

    // Destroying target entities automatically clears incoming links via SimWorld on_destroy hook!
    reg.destroy(sword);
    reg.destroy(foe1);

    REQUIRE_MESSAGE(rel.get_exclusive(hero, kEquippedIn, "right_hand"_id) == entt::null,
                    "destroyed sword target was not auto-cleared");
    REQUIRE_MESSAGE(rel.get_exclusive(hero, kEquippedIn, "left_hand"_id) == shield, "unrelated slot was clobbered");
    const auto remaining_targets = rel.get_multi(hero, kTargeting);
    REQUIRE_MESSAGE((remaining_targets.size() == 1u && remaining_targets[0] == foe2),
                    "destroyed multi target was not auto-cleared");
}

TEST_CASE("hierarchy_relations_prefab: test_prefab_inheritance_and_override") {
    SimWorld world;
    auto& reg = world.registry();
    auto& dyn = world.dynamic_storage();
    auto& prefabs = world.prefabs();

    constexpr StrId kStatsComp = "StatsComp"_id;
    SchemaDesc stats_schema{};
    stats_schema.type_id = kStatsComp;
    stats_schema.name = "StatsComp";
    stats_schema.size = sizeof(i32);
    stats_schema.align = alignof(i32);
    stats_schema.fields.push_back(FieldDesc{"hp", "hp"_id, 0, sizeof(i32), FieldKind::I32});
    REQUIRE_MESSAGE(dyn.register_component(stats_schema), "register dynamic StatsComp failed");

    auto encode_i32 = [](i32 v) {
        std::vector<byte> b(sizeof(i32));
        std::memcpy(b.data(), &v, sizeof(i32));
        return b;
    };

    PrefabBlueprint base_actor{};
    base_actor.id = "base_actor"_id;
    base_actor.transform = Transform{Vec3{1.0f, 2.0f, 3.0f}};
    base_actor.name = Name{"actor"_id};
    base_actor.dynamic_components[kStatsComp] = encode_i32(100);
    prefabs.register_prefab(base_actor);

    PrefabBlueprint elite_actor{};
    elite_actor.id = "elite_actor"_id;
    elite_actor.parent_id = "base_actor"_id;
    elite_actor.name = Name{"elite"_id};
    elite_actor.dynamic_components[kStatsComp] = encode_i32(250);
    prefabs.register_prefab(elite_actor);

    PrefabOverrides overrides{};
    overrides.transform = Transform{Vec3{9.0f, 8.0f, 7.0f}};

    const entt::entity inst = prefabs.instantiate(reg, "elite_actor"_id, &dyn, overrides);
    REQUIRE_MESSAGE(reg.valid(inst), "prefab instantiate failed");
    REQUIRE_MESSAGE(reg.get<PrefabRef>(inst).prefab_id == "elite_actor"_id, "PrefabRef mismatch");
    REQUIRE_MESSAGE(reg.get<Name>(inst).id == "elite"_id, "inherited/overridden Name mismatch");
    REQUIRE_MESSAGE(reg.get<Transform>(inst).position.x == 9.0f, "instance Transform override not applied");

    const auto* hp_ptr = static_cast<const i32*>(dyn.get(kStatsComp, inst));
    REQUIRE_MESSAGE((hp_ptr != nullptr && *hp_ptr == 250), "inherited dynamic component value mismatch");
}

} // namespace
