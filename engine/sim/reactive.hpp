#pragma once

// Thin helpers over EnTT 4.0 entt::reactive storages (supersedes deprecated entt::observer).

#include <engine/core/strings.hpp>

#include <entt/entity/registry.hpp>

namespace sim {

using ReactiveStorage = entt::registry::storage_for_type<entt::reactive>;
using ConstReactiveStorage = const ReactiveStorage;

[[nodiscard]] inline ReactiveStorage& GetReactiveStorage(entt::registry& registry, core::StrID id) {
    return registry.storage<entt::reactive>(id.hash);
}

[[nodiscard]] inline ConstReactiveStorage* GetReactiveStorage(const entt::registry& registry, core::StrID id) {
    return registry.storage<entt::reactive>(id.hash);
}

template <class T> inline ReactiveStorage& ObserveConstruct(entt::registry& registry, core::StrID id) {
    return GetReactiveStorage(registry, id).template on_construct<T>();
}

template <class T> inline ReactiveStorage& ObserveUpdate(entt::registry& registry, core::StrID id) {
    return GetReactiveStorage(registry, id).template on_update<T>();
}

template <class T> inline ReactiveStorage& ObserveDestroy(entt::registry& registry, core::StrID id) {
    return GetReactiveStorage(registry, id).template on_destroy<T>();
}

} // namespace sim
