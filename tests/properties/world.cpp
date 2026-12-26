#include <engine/sim/hierarchy.hpp>
#include <engine/sim/world.hpp>

#include "trial.hpp"

#include <array>

namespace {

using namespace sim;
using namespace core;
using core::StrID;

struct Model {
    sim::Entity entity = sim::kNullEntity;
    Transform transform{};
    StrID name{};
    sim::Entity parent = sim::kNullEntity;
    u32 depth = 0u;
    u32 children = 0u;
    bool teleported = false;
};

[[nodiscard]] bool SameBasis(const Transform& lhs, const Transform& rhs) noexcept {
    return lhs.position == rhs.position && lhs.scale == rhs.scale && lhs.rotation == rhs.rotation;
}

} // namespace

namespace properties {

void CheckWorld(Random& random) {
    std::array<Model, 6> expected{};
    SimWorld source;
    auto& registry = source.Registry();
    const usize count = static_cast<usize>(random.Range(0u, 5u)) + 1u;
    for (usize i = 0; i < count; ++i) {
        Model& item = expected[i];
        item.entity = registry.create();
        const auto coord = [&random]() { return static_cast<f32>(random.Range(0u, 31u)) - 16.0f; };
        const Vec3 scale{static_cast<f32>(random.Range(1u, 4u)), static_cast<f32>(random.Range(1u, 4u)),
                         static_cast<f32>(random.Range(1u, 4u))};
        item.transform = Transform{Vec3{coord(), coord(), coord()}, Quat{1.0f, 0.0f, 0.0f, 0.0f}, scale};
        registry.emplace<Transform>(item.entity, item.transform);
        item.name = StrID{(static_cast<u64>(random.NextU32()) << 32u) | static_cast<u64>(i)};
        registry.emplace<Name>(item.entity, Name{item.name});
        item.teleported = (random.NextU32() & 1u) != 0u;
        if (item.teleported) registry.emplace<Teleported>(item.entity);
        if (i > 0u && (random.NextU32() & 1u) != 0u) {
            const auto parent_index = static_cast<usize>(random.Range(0u, static_cast<u64>(i - 1u)));
            properties::Check(AttachChild(registry, item.entity, expected[parent_index].entity),
                              "valid hierarchy attach succeeds");
            item.parent = expected[parent_index].entity;
            item.depth = expected[parent_index].depth + 1u;
            expected[parent_index].children += 1u;
        }
    }

    const auto changed = static_cast<usize>(random.Range(0u, static_cast<u64>(count - 1u)));
    expected[changed].transform.position.x = static_cast<f32>(random.Range(0u, 15u)) + 100.0f;
    registry.get<Transform>(expected[changed].entity) = expected[changed].transform;
    const auto verify = [&](const SimWorld& world, std::string_view label) {
        const auto& reg = world.Registry();
        properties::Check(reg.view<Transform>().size() == count, label);
        properties::Check(reg.view<Name>().size() == count, label);
        for (usize i = 0; i < count; ++i) {
            const Model& item = expected[i];
            properties::Check(reg.valid(item.entity), label);
            properties::Check(SameBasis(reg.get<Transform>(item.entity), item.transform), label);
            properties::Check(reg.get<Name>(item.entity).id == item.name, label);
            properties::Check(reg.all_of<Teleported>(item.entity) == item.teleported, label);
            if (item.parent == sim::kNullEntity) {
                properties::Check(!reg.all_of<Parent>(item.entity), label);
            } else {
                const Parent& parent = reg.get<Parent>(item.entity);
                properties::Check(parent.parent == item.parent && parent.depth == item.depth, label);
            }
            const bool linked = item.parent != sim::kNullEntity || item.children > 0u;
            properties::Check(reg.all_of<Children>(item.entity) == linked, label);
            if (linked) properties::Check(reg.get<Children>(item.entity).count == item.children, label);
        }
    };
    verify(source, "generated world matches reference state");

    const WorldSnapshotBinary snapshot = SaveWorldBinary(source.Registry());
    properties::Check(!snapshot.bytes.empty(), "snapshot payload is non-empty");
    properties::Check(SaveWorldBinary(source.Registry()).bytes == snapshot.bytes, "snapshot save is deterministic");

    SimWorld restored;
    restored.Registry().emplace<Name>(restored.Registry().create(), Name{StrID{0xDEADBEEFULL}});
    properties::Check(LoadWorldBinary(restored.Registry(), snapshot.bytes), "snapshot load succeeds");
    properties::Check(restored.Registry().view<Name>().size() == count, "snapshot load replaces existing state");
    verify(restored, "restored world matches reference state");
    properties::Check(SaveWorldBinary(restored.Registry()).bytes == snapshot.bytes,
                      "restored snapshot is byte-identical");

    const Transform original = source.Registry().get<Transform>(expected[0].entity);
    restored.Registry().get<Transform>(expected[0].entity).position.x += 512.0f;
    properties::Check(SameBasis(source.Registry().get<Transform>(expected[0].entity), original),
                      "restored world owns independent component storage");
}

} // namespace properties
