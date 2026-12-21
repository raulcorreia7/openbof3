#include "luau_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>

namespace engine::sim {

namespace {

[[nodiscard]] entt::entity check_entity(lua_State* L, int idx) {
    const double raw = luaL_checknumber(L, idx);
    return static_cast<entt::entity>(static_cast<u64>(raw));
}

void push_entity(lua_State* L, entt::entity e) noexcept {
    lua_pushnumber(L, static_cast<double>(entt::to_integral(e)));
}

[[nodiscard]] FieldKind parse_field_kind(StrView s) noexcept {
    if (s == "bool") return FieldKind::Bool;
    if (s == "i32") return FieldKind::I32;
    if (s == "i64") return FieldKind::I64;
    if (s == "u32") return FieldKind::U32;
    if (s == "u64") return FieldKind::U64;
    if (s == "f32") return FieldKind::F32;
    if (s == "f64") return FieldKind::F64;
    if (s == "strid") return FieldKind::StrId;
    if (s == "entity") return FieldKind::Entity;
    if (s == "vec3") return FieldKind::Vec3;
    return FieldKind::F64;
}

[[nodiscard]] usize field_kind_size(FieldKind k) noexcept {
    switch (k) {
    case FieldKind::Bool:
        return 1;
    case FieldKind::I32:
    case FieldKind::U32:
    case FieldKind::F32:
        return 4;
    case FieldKind::I64:
    case FieldKind::U64:
    case FieldKind::F64:
    case FieldKind::StrId:
    case FieldKind::TextId:
        return 8;
    case FieldKind::Entity:
        return sizeof(entt::entity);
    case FieldKind::Vec3:
        return sizeof(Vec3);
    case FieldKind::Quat:
        return sizeof(Quat);
    case FieldKind::Bytes:
        return 8;
    }
    return 8;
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
    const float* v = luaL_checkvector(L, 2);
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

int ecs_define_component(lua_State* L) {
    auto* host = get_host(L);
    const char* name = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);

    SchemaDesc schema{};
    schema.type_id = StrId{name};
    schema.name = name;
    schema.align = 8;

    usize offset = 0;
    lua_pushnil(L);
    while (lua_next(L, 2) != 0) {
        if (lua_isstring(L, -2) && lua_isstring(L, -1)) {
            const char* fname = lua_tostring(L, -2);
            const char* ftype = lua_tostring(L, -1);
            const FieldKind kind = parse_field_kind(ftype);
            const usize fsize = field_kind_size(kind);
            usize falign = 1u;
            if (fsize >= 8u) {
                falign = 8u;
            } else if (fsize >= 4u) {
                falign = 4u;
            }
            offset = (offset + falign - 1u) & ~(falign - 1u);
            schema.fields.push_back(FieldDesc{fname, StrId{fname}, offset, fsize, kind});
            offset += fsize;
        }
        lua_pop(L, 1);
    }
    schema.size = offset == 0 ? 8u : ((offset + 7u) & ~usize{7});
    schema.layout_hash = compute_schema_hash(schema);

    const bool ok = host->storage().register_component(schema);
    if (ok) {
        if (host->pending)
            host->pending->schemas.push_back(schema.type_id);
        else
            host->world.reflection().register_schema(std::move(schema));
    }
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int ecs_set_component(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity e = check_entity(L, 1);
    const char* comp_name = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TTABLE);

    if (!host->valid(e)) {
        lua_pushboolean(L, 0);
        return 1;
    }

    const StrId cid{comp_name};
    auto& dyn = host->storage();
    const SchemaDesc* schema = dyn.schema(cid);
    if (schema == nullptr) {
        lua_pushboolean(L, 0);
        return 1;
    }

    void* ptr = dyn.get(cid, e);
    if (ptr == nullptr) {
        ptr = dyn.emplace(cid, e);
    }
    if (ptr == nullptr) {
        lua_pushboolean(L, 0);
        return 1;
    }

    auto* raw = static_cast<byte*>(ptr);
    for (const FieldDesc& f : schema->fields) {
        lua_getfield(L, 3, f.name.c_str());
        if (!lua_isnil(L, -1)) {
            byte* dst = raw + f.offset;
            switch (f.kind) {
            case FieldKind::Bool: {
                const u8 v = lua_toboolean(L, -1) != 0 ? 1u : 0u;
                std::memcpy(dst, &v, 1);
                break;
            }
            case FieldKind::I32: {
                const i32 v = static_cast<i32>(lua_tonumber(L, -1));
                std::memcpy(dst, &v, sizeof(v));
                break;
            }
            case FieldKind::I64: {
                const i64 v = static_cast<i64>(lua_tonumber(L, -1));
                std::memcpy(dst, &v, sizeof(v));
                break;
            }
            case FieldKind::U32: {
                const u32 v = static_cast<u32>(lua_tonumber(L, -1));
                std::memcpy(dst, &v, sizeof(v));
                break;
            }
            case FieldKind::U64:
            case FieldKind::StrId:
            case FieldKind::TextId: {
                const u64 v = static_cast<u64>(lua_tonumber(L, -1));
                std::memcpy(dst, &v, sizeof(v));
                break;
            }
            case FieldKind::F32: {
                const f32 v = static_cast<f32>(lua_tonumber(L, -1));
                std::memcpy(dst, &v, sizeof(v));
                break;
            }
            case FieldKind::F64: {
                const f64 v = lua_tonumber(L, -1);
                std::memcpy(dst, &v, sizeof(v));
                break;
            }
            case FieldKind::Vec3: {
                if (const float* v = lua_tovector(L, -1)) {
                    const Vec3 vec{v[0], v[1], v[2]};
                    std::memcpy(dst, &vec, sizeof(vec));
                }
                break;
            }
            default:
                break;
            }
        }
        lua_pop(L, 1);
    }

    lua_pushboolean(L, 1);
    return 1;
}

int ecs_get_component(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity e = check_entity(L, 1);
    const char* comp_name = luaL_checkstring(L, 2);

    if (!host->valid(e)) {
        lua_pushnil(L);
        return 1;
    }

    const StrId cid{comp_name};
    const auto& dyn = host->storage();
    const SchemaDesc* schema = dyn.schema(cid);
    const void* ptr = dyn.get(cid, e);
    if (schema == nullptr || ptr == nullptr) {
        lua_pushnil(L);
        return 1;
    }

    lua_newtable(L);
    const auto* raw = static_cast<const byte*>(ptr);
    for (const FieldDesc& f : schema->fields) {
        const byte* src = raw + f.offset;
        switch (f.kind) {
        case FieldKind::Bool: {
            u8 v = 0;
            std::memcpy(&v, src, 1);
            lua_pushboolean(L, v != 0 ? 1 : 0);
            break;
        }
        case FieldKind::I32: {
            i32 v = 0;
            std::memcpy(&v, src, sizeof(v));
            lua_pushnumber(L, static_cast<double>(v));
            break;
        }
        case FieldKind::I64: {
            i64 v = 0;
            std::memcpy(&v, src, sizeof(v));
            lua_pushnumber(L, static_cast<double>(v));
            break;
        }
        case FieldKind::U32: {
            u32 v = 0;
            std::memcpy(&v, src, sizeof(v));
            lua_pushnumber(L, static_cast<double>(v));
            break;
        }
        case FieldKind::U64:
        case FieldKind::StrId:
        case FieldKind::TextId: {
            u64 v = 0;
            std::memcpy(&v, src, sizeof(v));
            lua_pushnumber(L, static_cast<double>(v));
            break;
        }
        case FieldKind::F32: {
            f32 v = 0.0f;
            std::memcpy(&v, src, sizeof(v));
            lua_pushnumber(L, static_cast<double>(v));
            break;
        }
        case FieldKind::F64: {
            f64 v = 0.0;
            std::memcpy(&v, src, sizeof(v));
            lua_pushnumber(L, v);
            break;
        }
        case FieldKind::Vec3: {
            Vec3 v{};
            std::memcpy(&v, src, sizeof(v));
            lua_pushvector(L, v.x, v.y, v.z);
            break;
        }
        default:
            lua_pushnil(L);
            break;
        }
        lua_setfield(L, -2, f.name.c_str());
    }
    return 1;
}

int ecs_set_relation(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity src = check_entity(L, 1);
    const char* rel = luaL_checkstring(L, 2);
    const entt::entity tgt = check_entity(L, 3);
    const StrId slot = lua_isstring(L, 4) ? StrId{lua_tostring(L, 4)} : StrId{};
    host->relations().set_exclusive(src, StrId{rel}, tgt, slot);
    return 0;
}

int ecs_get_relation(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity src = check_entity(L, 1);
    const char* rel = luaL_checkstring(L, 2);
    const StrId slot = lua_isstring(L, 3) ? StrId{lua_tostring(L, 3)} : StrId{};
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
    const char* rel = luaL_checkstring(L, 2);
    const entt::entity tgt = check_entity(L, 3);
    host->relations().add_multi(src, StrId{rel}, tgt);
    return 0;
}

int ecs_query_relations(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity src = check_entity(L, 1);
    const char* rel = luaL_checkstring(L, 2);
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
