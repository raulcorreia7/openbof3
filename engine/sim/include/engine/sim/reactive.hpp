#pragma once

// Thin helpers over EnTT 4.0 entt::reactive storages (supersedes deprecated entt::observer).

#include <engine/base/strings.hpp>

#include <entt/entity/registry.hpp>

namespace sim {

using ReactiveStorage = entt::registry::storage_for_type<entt::reactive>;
using ConstReactiveStorage = const ReactiveStorage;

[[nodiscard]] inline ReactiveStorage& reactive_storage(entt::registry& registry, core::StrID id) {
    return registry.storage<entt::reactive>(id.hash);
}

[[nodiscard]] inline ConstReactiveStorage* reactive_storage(const entt::registry& registry, core::StrID id) {
    return registry.storage<entt::reactive>(id.hash);
}

template <class T> inline ReactiveStorage& observe_construct(entt::registry& registry, core::StrID id) {
    return reactive_storage(registry, id).template on_construct<T>();
}

template <class T> inline ReactiveStorage& observe_update(entt::registry& registry, core::StrID id) {
    return reactive_storage(registry, id).template on_update<T>();
}

template <class T> inline ReactiveStorage& observe_destroy(entt::registry& registry, core::StrID id) {
    return reactive_storage(registry, id).template on_destroy<T>();
}

} // namespace sim
