#include <engine/sim/hierarchy.hpp>
#include <engine/sim/world.hpp>

#include "trial.hpp"

#include <array>

namespace {

using namespace engine::sim;
using namespace engine::types;
using engine::core::StrId;

struct Model {
    entt::entity entity = entt::null;
    Transform transform{};
    StrId name{};
    entt::entity parent = entt::null;
    u32 depth = 0u;
    u32 children = 0u;
    bool teleported = false;
};

[[nodiscard]] bool same_basis(const Transform& lhs, const Transform& rhs) noexcept {
    return lhs.position == rhs.position && lhs.scale == rhs.scale && lhs.rotation == rhs.rotation;
}

} // namespace

namespace properties {

void check_world(Random& random) {
    std::array<Model, 6> expected{};
    SimWorld source;
    auto& registry = source.registry();
    const usize count = static_cast<usize>(random.range(0u, 5u)) + 1u;
    for (usize i = 0; i < count; ++i) {
        Model& item = expected[i];
        item.entity = registry.create();
        const auto coord = [&random]() { return static_cast<f32>(random.range(0u, 31u)) - 16.0f; };
        const Vec3 scale{static_cast<f32>(random.range(1u, 4u)), static_cast<f32>(random.range(1u, 4u)),
                         static_cast<f32>(random.range(1u, 4u))};
        item.transform = Transform{Vec3{coord(), coord(), coord()}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, scale};
        registry.emplace<Transform>(item.entity, item.transform);
        item.name = StrId{(static_cast<u64>(random.next_u32()) << 32u) | static_cast<u64>(i)};
        registry.emplace<Name>(item.entity, Name{item.name});
        item.teleported = (random.next_u32() & 1u) != 0u;
        if (item.teleported) registry.emplace<Teleported>(item.entity);
        if (i > 0u && (random.next_u32() & 1u) != 0u) {
            const auto parent_index = static_cast<usize>(random.range(0u, static_cast<u64>(i - 1u)));
            properties::check(attach_child(registry, item.entity, expected[parent_index].entity),
                              "valid hierarchy attach succeeds");
            item.parent = expected[parent_index].entity;
            item.depth = expected[parent_index].depth + 1u;
            expected[parent_index].children += 1u;
        }
    }

    const auto changed = static_cast<usize>(random.range(0u, static_cast<u64>(count - 1u)));
    expected[changed].transform.position.x = static_cast<f32>(random.range(0u, 15u)) + 100.0f;
    registry.get<Transform>(expected[changed].entity) = expected[changed].transform;
    const auto verify = [&](const SimWorld& world, std::string_view label) {
        const auto& reg = world.registry();
        properties::check(reg.view<Transform>().size() == count, label);
        properties::check(reg.view<Name>().size() == count, label);
        for (usize i = 0; i < count; ++i) {
            const Model& item = expected[i];
            properties::check(reg.valid(item.entity), label);
            properties::check(same_basis(reg.get<Transform>(item.entity), item.transform), label);
            properties::check(reg.get<Name>(item.entity).id == item.name, label);
            properties::check(reg.all_of<Teleported>(item.entity) == item.teleported, label);
            if (item.parent == entt::null) {
                properties::check(!reg.all_of<Parent>(item.entity), label);
            } else {
                const Parent& parent = reg.get<Parent>(item.entity);
                properties::check(parent.parent == item.parent && parent.depth == item.depth, label);
            }
            const bool linked = item.parent != entt::null || item.children > 0u;
            properties::check(reg.all_of<Children>(item.entity) == linked, label);
            if (linked) properties::check(reg.get<Children>(item.entity).count == item.children, label);
        }
    };
    verify(source, "generated world matches reference state");

    const WorldSnapshotBinary snapshot = save_world_binary(source.registry());
    properties::check(!snapshot.bytes.empty(), "snapshot payload is non-empty");
    properties::check(save_world_binary(source.registry()).bytes == snapshot.bytes, "snapshot save is deterministic");

    SimWorld restored;
    restored.registry().emplace<Name>(restored.registry().create(), Name{StrId{0xDEADBEEFULL}});
    properties::check(load_world_binary(restored.registry(), snapshot.bytes), "snapshot load succeeds");
    properties::check(restored.registry().view<Name>().size() == count, "snapshot load replaces existing state");
    verify(restored, "restored world matches reference state");
    properties::check(save_world_binary(restored.registry()).bytes == snapshot.bytes,
                      "restored snapshot is byte-identical");

    const Transform original = source.registry().get<Transform>(expected[0].entity);
    restored.registry().get<Transform>(expected[0].entity).position.x += 512.0f;
    properties::check(same_basis(source.registry().get<Transform>(expected[0].entity), original),
                      "restored world owns independent component storage");
}

} // namespace properties
