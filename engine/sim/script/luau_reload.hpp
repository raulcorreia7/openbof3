#pragma once

#include <engine/sim/luau_host.hpp>

namespace sim {

// Control scripts can observe their own changes. Only a successful load may notify the live registry.
class LuauReload {
public:
    explicit LuauReload(SimWorld& world) : m_world(world) {}

    Entity Create();
    void destroy(Entity entity);
    void Move(Entity entity, Vec3 position);
    [[nodiscard]] const Transform* transform(Entity entity) const;
    [[nodiscard]] bool Valid(Entity entity) const;
    [[nodiscard]] DynamicPodStorage& Storage();
    [[nodiscard]] RelationStore& Relations();
    void Commit();
    void ExcludeSystem(StrID id);
    [[nodiscard]] bool HasSystem(StrID id) const;
    [[nodiscard]] bool RegisterSystem(StrID id);
    const ModSaveStore* restored{};

    std::vector<LuauNamedEvent> events;
    struct PendingStructuredEvent {
        StrID name{};
        std::vector<std::pair<Str, LuauScalar>> fields;
        bool from_script = false;
    };
    std::vector<PendingStructuredEvent> structured_events;
    std::vector<PendingStructuredEvent> hook_events;
    std::vector<StrID> schemas;

private:
    enum class Kind : u8 { Create, Destroy, Move };
    struct Edit {
        Kind kind;
        Entity entity;
        Vec3 position{};
    };

    EntityStore& Entities();

    SimWorld& m_world;
    Opt<EntityStore> m_entities;
    Opt<DynamicPodStorage> m_storage;
    Opt<RelationStore> m_relations;
    std::vector<Edit> m_edits;
    std::vector<StrID> m_removed;
    std::vector<StrID> m_added;
};

} // namespace sim
