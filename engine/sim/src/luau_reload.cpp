#include "luau_reload.hpp"

#include <algorithm>
#include <entt/entity/snapshot.hpp>

namespace engine::sim {

entt::registry& LuauReload::entities() {
    if (entities_) return *entities_;
    // EnTT's entity snapshot preserves generations and the free list without copying game components.
    auto& preview = entities_.emplace();
    std::vector<entt::id_type> ids;
    ids.reserve(world_.registry().storage<entt::entity>().size() + 2);
    auto store = [&](auto value) { ids.push_back(static_cast<entt::id_type>(value)); };
    entt::snapshot{world_.registry()}.get<entt::entity>(store);
    auto next = ids.begin();
    auto load = [&]<class T>(T& value) { value = static_cast<T>(*next++); };
    entt::snapshot_loader{preview}.get<entt::entity>(load);
    return preview;
}

bool LuauReload::valid(entt::entity entity) const {
    return entities_ ? entities_->valid(entity) : world_.registry().valid(entity);
}

entt::entity LuauReload::create() {
    const auto id = entities().create();
    edits_.push_back({Kind::Create, id});
    return id;
}

void LuauReload::destroy(entt::entity entity) {
    entities().destroy(entity);
    storage().on_entity_destroyed(entity);
    relations().on_entity_destroyed(entity);
    edits_.push_back({Kind::Destroy, entity});
}

void LuauReload::move(entt::entity entity, Vec3 position) {
    entities().emplace_or_replace<Transform>(entity, Transform{position});
    edits_.push_back({Kind::Move, entity, position});
}

const Transform* LuauReload::transform(entt::entity entity) const {
    if (entities_) {
        if (const auto* changed = entities_->try_get<Transform>(entity)) return changed;
    }
    return world_.registry().try_get<Transform>(entity);
}

DynamicPodStorage& LuauReload::storage() {
    if (!storage_) storage_.emplace(world_.dynamic_storage());
    return *storage_;
}

RelationStore& LuauReload::relations() {
    if (!relations_) relations_.emplace(world_.relations());
    return *relations_;
}

void LuauReload::commit() {
    auto& registry = world_.registry();
    for (const auto& edit : edits_) {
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
    if (relations_) world_.relations() = std::move(*relations_);
    if (storage_) world_.dynamic_storage() = std::move(*storage_);
    for (const auto id : schemas) world_.reflection().register_schema(*world_.dynamic_storage().schema(id));
    for (const auto& event : events) world_.event_bus().emit<LuauNamedEvent>(event);
}

void LuauReload::exclude_system(StrId id) {
    removed_.push_back(id);
}

bool LuauReload::has_system(StrId id) const {
    return std::ranges::contains(added_, id) ||
           (!std::ranges::contains(removed_, id) && world_.scheduler().has_system(id));
}

bool LuauReload::register_system(StrId id) {
    if (id.empty() || has_system(id)) return false;
    added_.push_back(id);
    return true;
}

} // namespace engine::sim
