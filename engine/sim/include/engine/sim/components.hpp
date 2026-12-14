#pragma once

// Core engine-owned POD ECS components instantiated and exported by libengine_sim.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <entt/entity/entity.hpp>

namespace engine::sim {

using namespace engine::types;
using engine::core::StrId;
using engine::core::TextId;

struct Transform {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    Vec3 scale{1.0f, 1.0f, 1.0f};
};

struct PrevTransform {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    Vec3 scale{1.0f, 1.0f, 1.0f};
};

struct WorldTransform {
    Mat4 matrix{1.0f};
};

struct Teleported {};

struct Name {
    StrId id{};
};

struct Parent {
    entt::entity parent = entt::null;
    u32 depth = 0;
};

struct Children {
    entt::entity first_child = entt::null;
    entt::entity next_sibling = entt::null;
    entt::entity prev_sibling = entt::null;
    u32 count = 0;
};

struct PrefabRef {
    StrId prefab_id{};
};

static_assert(std::is_trivially_copyable_v<Transform>);
static_assert(std::is_trivially_copyable_v<PrevTransform>);
static_assert(std::is_trivially_copyable_v<WorldTransform>);
static_assert(std::is_trivially_copyable_v<Name>);
static_assert(std::is_trivially_copyable_v<Parent>);
static_assert(std::is_trivially_copyable_v<Children>);
static_assert(std::is_trivially_copyable_v<PrefabRef>);

} // namespace engine::sim
