#pragma once

#include <engine/sim/luau_host.hpp>

namespace engine::sim {

// Control scripts can observe their own changes. Only a successful load may notify the live registry.
class LuauReload {
public:
    explicit LuauReload(SimWorld& world) : world_(world) {}

    entt::entity create();
    void destroy(entt::entity entity);
    void move(entt::entity entity, Vec3 position);
    [[nodiscard]] const Transform* transform(entt::entity entity) const;
    [[nodiscard]] bool valid(entt::entity entity) const;
    [[nodiscard]] DynamicPodStorage& storage();
    [[nodiscard]] RelationStore& relations();
    void commit();
    void discard_rules();

    std::vector<LuauNamedEvent> events;
    std::vector<StrId> schemas;
    std::vector<StrId> pipelines;

private:
    enum class Kind : u8 { Create, Destroy, Move };
    struct Edit {
        Kind kind;
        entt::entity entity;
        Vec3 position{};
    };

    entt::registry& entities();

    SimWorld& world_;
    Opt<entt::registry> entities_;
    Opt<DynamicPodStorage> storage_;
    Opt<RelationStore> relations_;
    std::vector<Edit> edits_;
};

} // namespace engine::sim
