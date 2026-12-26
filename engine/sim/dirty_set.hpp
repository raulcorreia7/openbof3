#pragma once

// Lightweight dirty-entity set tracked per StrID in EntityStore::ctx().

#include <engine/core/strings.hpp>
#include <engine/sim/entity_store.hpp>

#include <ankerl/unordered_dense.h>
#include <vector>

namespace sim {

class DirtySet {
public:
    void Push(Entity entity) {
        if (entity != kNullEntity) m_entities.insert(entity);
    }

    [[nodiscard]] bool Contains(Entity entity) const noexcept { return m_entities.contains(entity); }
    [[nodiscard]] bool Empty() const noexcept { return m_entities.empty(); }
    [[nodiscard]] usize Size() const noexcept { return m_entities.size(); }
    void Clear() noexcept { m_entities.clear(); }

    [[nodiscard]] auto begin() const noexcept { return m_entities.begin(); }
    [[nodiscard]] auto end() const noexcept { return m_entities.end(); }

private:
    ankerl::unordered_dense::set<Entity> m_entities{};
};

struct DirtySetRegistry {
    ankerl::unordered_dense::map<core::StrID, DirtySet> sets{};
    std::vector<ScopedSignal> signals{};
};

[[nodiscard]] inline DirtySet& GetDirtySet(EntityStore& store, core::StrID id) {
    auto* reg = store.ctx().find<DirtySetRegistry>();
    if (reg == nullptr) reg = &store.ctx().emplace<DirtySetRegistry>();
    return reg->sets[id];
}

[[nodiscard]] inline const DirtySet* GetDirtySet(const EntityStore& store, core::StrID id) noexcept {
    const auto* reg = store.ctx().find<DirtySetRegistry>();
    if (reg == nullptr) return nullptr;
    const auto it = reg->sets.find(id);
    return it != reg->sets.end() ? &it->second : nullptr;
}

template <class T> inline DirtySet& ObserveConstruct(EntityStore& store, core::StrID id) {
    auto& dirty = GetDirtySet(store, id);
    auto& reg = store.ctx().get<DirtySetRegistry>();
    reg.signals.push_back(
        store.on_construct<T>().Connect([id](EntityStore& s, Entity e) { GetDirtySet(s, id).Push(e); }));
    return dirty;
}

template <class T> inline DirtySet& ObserveUpdate(EntityStore& store, core::StrID id) {
    auto& dirty = GetDirtySet(store, id);
    auto& reg = store.ctx().get<DirtySetRegistry>();
    reg.signals.push_back(store.on_update<T>().Connect([id](EntityStore& s, Entity e) { GetDirtySet(s, id).Push(e); }));
    return dirty;
}

template <class T> inline DirtySet& ObserveDestroy(EntityStore& store, core::StrID id) {
    auto& dirty = GetDirtySet(store, id);
    auto& reg = store.ctx().get<DirtySetRegistry>();
    reg.signals.push_back(
        store.on_destroy<T>().Connect([id](EntityStore& s, Entity e) { GetDirtySet(s, id).Push(e); }));
    return dirty;
}

} // namespace sim
