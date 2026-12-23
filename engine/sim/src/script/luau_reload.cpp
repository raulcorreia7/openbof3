#include "luau_reload.hpp"

#include "luau_internal.hpp"

#include <algorithm>
#include <entt/entity/snapshot.hpp>

namespace sim {

entt::registry& LuauReload::Entities() {
    if (m_entities) return *m_entities;
    // EnTT's entity snapshot preserves generations and the free list without copying game components.
    auto& preview = m_entities.emplace();
    std::vector<entt::id_type> ids;
    ids.reserve(m_world.Registry().storage<entt::entity>().size() + 2);
    auto store = [&](auto value) { ids.push_back(static_cast<entt::id_type>(value)); };
    entt::snapshot{m_world.Registry()}.get<entt::entity>(store);
    auto next = ids.begin();
    auto load = [&]<class T>(T& value) { value = static_cast<T>(*next++); };
    entt::snapshot_loader{preview}.get<entt::entity>(load);
    return preview;
}

bool LuauReload::Valid(entt::entity entity) const {
    return m_entities ? m_entities->valid(entity) : m_world.Registry().valid(entity);
}

entt::entity LuauReload::Create() {
    const auto id = Entities().create();
    m_edits.push_back({Kind::Create, id});
    return id;
}

void LuauReload::destroy(entt::entity entity) {
    Entities().destroy(entity);
    Storage().OnEntityDestroyed(entity);
    Relations().OnEntityDestroyed(entity);
    m_edits.push_back({Kind::Destroy, entity});
}

void LuauReload::Move(entt::entity entity, Vec3 position) {
    Entities().emplace_or_replace<Transform>(entity, Transform{position});
    m_edits.push_back({Kind::Move, entity, position});
}

const Transform* LuauReload::transform(entt::entity entity) const {
    if (m_entities) {
        if (const auto* changed = m_entities->try_get<Transform>(entity)) return changed;
    }
    return m_world.Registry().try_get<Transform>(entity);
}

DynamicPodStorage& LuauReload::Storage() {
    if (!m_storage) m_storage.emplace(m_world.DynamicStorage());
    return *m_storage;
}

RelationStore& LuauReload::Relations() {
    if (!m_relations) m_relations.emplace(m_world.Relations());
    return *m_relations;
}

void LuauReload::Commit() {
    auto& registry = m_world.Registry();
    for (const auto& edit : m_edits) {
        switch (edit.kind) {
        case Kind::Create:
            (void)registry.create(edit.entity);
            break;
        case Kind::Destroy:
            registry.destroy(edit.entity);
            break;
        case Kind::Move:
            registry.emplace_or_replace<Transform>(edit.entity, Transform{edit.position});
            break;
        }
    }
    if (m_relations) m_world.Relations() = std::move(*m_relations);
    if (m_storage) m_world.DynamicStorage() = std::move(*m_storage);
    for (const auto id : schemas) m_world.Reflection().RegisterSchema(*m_world.DynamicStorage().FindSchema(id));
    for (const auto& event : events) m_world.EventsBus().Emit<LuauNamedEvent>(event);
    for (const auto& event : structured_events) {
        m_world.EventsBus().Emit<LuauStructuredEvent>(LuauStructuredEvent{event.name, event.fields, event.from_script});
    }
    for (const auto& event : hook_events) {
        m_world.EventsBus().Emit<ScriptHookEvent>(ScriptHookEvent{event.name, event.fields});
    }
}

void LuauReload::ExcludeSystem(StrID id) {
    m_removed.push_back(id);
}

bool LuauReload::HasSystem(StrID id) const {
    return std::ranges::contains(m_added, id) ||
           (!std::ranges::contains(m_removed, id) && m_world.Scheduler().HasSystem(id));
}

bool LuauReload::RegisterSystem(StrID id) {
    if (id.empty() || HasSystem(id)) return false;
    m_added.push_back(id);
    return true;
}

} // namespace sim
