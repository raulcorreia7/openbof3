#include "luau_values.hpp"

namespace engine::sim {
namespace {

void push_entity(lua_State* state, entt::entity entity) {
    lua_pushnumber(state, static_cast<f64>(entt::to_integral(entity)));
}

StrId optional_slot(lua_State* state, int index) {
    return lua_isnoneornil(state, index) ? StrId{} : StrId{checked_name(state, index)};
}

int ecs_create(lua_State* L) {
    auto* host = get_host(L);
    push_entity(L, host->pending ? host->pending->create() : host->world.registry().create());
    return 1;
}

int ecs_destroy(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity e = check_entity(L, 1);
    if (host->valid(e)) {
        if (host->pending)
            host->pending->destroy(e);
        else
            host->world.registry().destroy(e);
    }
    return 0;
}

int ecs_valid(lua_State* L) {
    auto* host = get_host(L);
    lua_pushboolean(L, host->valid(check_entity(L, 1)) ? 1 : 0);
    return 1;
}

int ecs_set_transform(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity e = check_entity(L, 1);
    const f32* v = luaL_checkvector(L, 2);
    if (!finite_vector(v)) luaL_error(L, "Transform position must be finite");
    if (host->valid(e)) {
        const Vec3 position{v[0], v[1], v[2]};
        if (host->pending)
            host->pending->move(e, position);
        else
            host->world.registry().emplace_or_replace<Transform>(e, Transform{position});
    }
    return 0;
}

int ecs_get_transform(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity e = check_entity(L, 1);
    if (host->valid(e)) {
        if (const auto* tr =
                host->pending ? host->pending->transform(e) : host->world.registry().try_get<Transform>(e)) {
            lua_pushvector(L, tr->position.x, tr->position.y, tr->position.z);
            return 1;
        }
    }
    lua_pushnil(L);
    return 1;
}

int ecs_set_relation(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity src = check_entity(L, 1);
    const StrView rel = checked_name(L, 2);
    const entt::entity tgt = check_entity(L, 3);
    const auto slot = optional_slot(L, 4);
    if (!host->valid(src) || !host->valid(tgt)) luaL_error(L, "Invalid relation endpoint");
    host->relations().set_exclusive(src, StrId{rel}, tgt, slot);
    return 0;
}

int ecs_get_relation(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity src = check_entity(L, 1);
    const StrView rel = checked_name(L, 2);
    const auto slot = optional_slot(L, 3);
    const entt::entity tgt = host->relations().get_exclusive(src, StrId{rel}, slot);
    if (tgt == entt::null) {
        lua_pushnil(L);
    } else {
        push_entity(L, tgt);
    }
    return 1;
}

int ecs_add_multi_relation(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity src = check_entity(L, 1);
    const StrView rel = checked_name(L, 2);
    const entt::entity tgt = check_entity(L, 3);
    if (!host->valid(src) || !host->valid(tgt)) luaL_error(L, "Invalid relation endpoint");
    host->relations().add_multi(src, StrId{rel}, tgt);
    return 0;
}

int ecs_query_relations(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity src = check_entity(L, 1);
    const StrView rel = checked_name(L, 2);
    const auto targets = host->relations().get_multi(src, StrId{rel});
    lua_createtable(L, static_cast<int>(targets.size()), 0);
    for (usize i = 0; i < targets.size(); ++i) {
        push_entity(L, targets[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

} // namespace

void register_luau_ecs_bridge(lua_State* L, LuauHost::Impl* host) {
    push_lib_table(L, host, "ecs",
                   {
                       {"create", &ecs_create},
                       {"destroy", &ecs_destroy},
                       {"valid", &ecs_valid},
                       {"set_transform", &ecs_set_transform},
                       {"get_transform", &ecs_get_transform},
                       {"define_component", &ecs_define_component},
                       {"set_component", &ecs_set_component},
                       {"get_component", &ecs_get_component},
                       {"set_relation", &ecs_set_relation},
                       {"get_relation", &ecs_get_relation},
                       {"add_multi_relation", &ecs_add_multi_relation},
                       {"query_relations", &ecs_query_relations},
                   });
}

} // namespace engine::sim
