#include "luau_values.hpp"

namespace sim {
namespace {

void PushEntity(lua_State* state, entt::entity entity) {
    lua_pushnumber(state, static_cast<f64>(entt::to_integral(entity)));
}

StrID OptionalSlot(lua_State* state, int index) {
    return lua_isnoneornil(state, index) ? StrID{} : StrID{CheckedName(state, index)};
}

int EcsCreate(lua_State* l) {
    auto* host = GetHost(l);
    PushEntity(l, host->pending ? host->pending->Create() : host->world.Registry().create());
    return 1;
}

int EcsDestroy(lua_State* l) {
    auto* host = GetHost(l);
    const entt::entity e = CheckEntity(l, 1);
    if (host->Valid(e)) {
        if (host->pending)
            host->pending->destroy(e);
        else
            host->world.Registry().destroy(e);
    }
    return 0;
}

int EcsValid(lua_State* l) {
    auto* host = GetHost(l);
    lua_pushboolean(l, host->Valid(CheckEntity(l, 1)) ? 1 : 0);
    return 1;
}

int EcsSetTransform(lua_State* l) {
    auto* host = GetHost(l);
    const entt::entity e = CheckEntity(l, 1);
    const f32* v = luaL_checkvector(l, 2);
    if (!FiniteVector(v)) luaL_error(l, "Transform position must be finite");
    if (host->Valid(e)) {
        const Vec3 position{v[0], v[1], v[2]};
        if (host->pending)
            host->pending->Move(e, position);
        else
            host->world.Registry().emplace_or_replace<Transform>(e, Transform{position});
    }
    return 0;
}

int EcsGetTransform(lua_State* l) {
    auto* host = GetHost(l);
    const entt::entity e = CheckEntity(l, 1);
    if (host->Valid(e)) {
        if (const auto* tr =
                host->pending ? host->pending->transform(e) : host->world.Registry().try_get<Transform>(e)) {
            lua_pushvector(l, tr->position.x, tr->position.y, tr->position.z);
            return 1;
        }
    }
    lua_pushnil(l);
    return 1;
}

int EcsHasComponent(lua_State* state) {
    auto& host = *GetHost(state);
    const auto entity = CheckEntity(state, 1);
    const StrID id{CheckedName(state, 2)};
    lua_pushboolean(state, (host.Valid(entity) && host.Storage().Has(id, entity)) ? 1 : 0);
    return 1;
}

int EcsRemoveComponent(lua_State* state) {
    auto& host = *GetHost(state);
    const auto entity = CheckEntity(state, 1);
    const StrID id{CheckedName(state, 2)};
    lua_pushboolean(state, (host.Valid(entity) && host.Storage().Remove(id, entity)) ? 1 : 0);
    return 1;
}

int EcsQuery(lua_State* state) {
    auto& host = *GetHost(state);
    const StrID id{CheckedName(state, 1)};
    const auto entities = host.Storage().Entities(id);
    lua_createtable(state, static_cast<int>(entities.size()), 0);
    int out_idx = 1;
    for (const entt::entity e : entities) {
        if (!host.Valid(e)) continue;
        PushEntity(state, e);
        lua_rawseti(state, -2, out_idx++);
    }
    return 1;
}

int EcsSetRelation(lua_State* l) {
    auto* host = GetHost(l);
    const entt::entity src = CheckEntity(l, 1);
    const StrView rel = CheckedName(l, 2);
    const entt::entity tgt = CheckEntity(l, 3);
    const auto slot = OptionalSlot(l, 4);
    if (!host->Valid(src) || !host->Valid(tgt)) luaL_error(l, "Invalid relation endpoint");
    host->Relations().SetExclusive(src, StrID{rel}, tgt, slot);
    return 0;
}

int EcsGetRelation(lua_State* l) {
    auto* host = GetHost(l);
    const entt::entity src = CheckEntity(l, 1);
    const StrView rel = CheckedName(l, 2);
    const auto slot = OptionalSlot(l, 3);
    const entt::entity tgt = host->Relations().GetExclusive(src, StrID{rel}, slot);
    if (tgt == entt::null) {
        lua_pushnil(l);
    } else {
        PushEntity(l, tgt);
    }
    return 1;
}

int EcsAddMultiRelation(lua_State* l) {
    auto* host = GetHost(l);
    const entt::entity src = CheckEntity(l, 1);
    const StrView rel = CheckedName(l, 2);
    const entt::entity tgt = CheckEntity(l, 3);
    if (!host->Valid(src) || !host->Valid(tgt)) luaL_error(l, "Invalid relation endpoint");
    host->Relations().AddMulti(src, StrID{rel}, tgt);
    return 0;
}

int EcsQueryRelations(lua_State* l) {
    auto* host = GetHost(l);
    const entt::entity src = CheckEntity(l, 1);
    const StrView rel = CheckedName(l, 2);
    const auto targets = host->Relations().GetMulti(src, StrID{rel});
    lua_createtable(l, static_cast<int>(targets.size()), 0);
    for (usize i = 0; i < targets.size(); ++i) {
        PushEntity(l, targets[i]);
        lua_rawseti(l, -2, static_cast<int>(i + 1));
    }
    return 1;
}

} // namespace

void RegisterLuauEcsBridge(lua_State* l, LuauHost::Impl* host) {
    PushLibTable(l, host, "ecs",
                 {
                     {"create", &EcsCreate},
                     {"destroy", &EcsDestroy},
                     {"valid", &EcsValid},
                     {"set_transform", &EcsSetTransform},
                     {"get_transform", &EcsGetTransform},
                     {"define_component", &EcsDefineComponent},
                     {"set_component", &EcsSetComponent},
                     {"get_component", &EcsGetComponent},
                     {"has_component", &EcsHasComponent},
                     {"remove_component", &EcsRemoveComponent},
                     {"query", &EcsQuery},
                     {"set_relation", &EcsSetRelation},
                     {"get_relation", &EcsGetRelation},
                     {"add_multi_relation", &EcsAddMultiRelation},
                     {"query_relations", &EcsQueryRelations},
                 });
}

} // namespace sim
