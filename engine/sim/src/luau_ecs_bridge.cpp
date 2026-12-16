#include <engine/core/log.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace engine::sim {

namespace {

[[nodiscard]] LuauHost::Impl* get_host(lua_State* L) noexcept {
    return static_cast<LuauHost::Impl*>(lua_touserdata(L, lua_upvalueindex(1)));
}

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

[[nodiscard]] SimPhase parse_phase(StrView s) noexcept {
    if (s == "PreSim") return SimPhase::PreSim;
    if (s == "Input") return SimPhase::Input;
    if (s == "Sim") return SimPhase::Sim;
    if (s == "Rules") return SimPhase::Rules;
    if (s == "Physics") return SimPhase::Physics;
    if (s == "PostSim") return SimPhase::PostSim;
    if (s == "RenderPrep") return SimPhase::RenderPrep;
    return SimPhase::Sim;
}

[[nodiscard]] RuleStage parse_rule_stage(StrView s) noexcept {
    if (s == "before") return RuleStage::Before;
    if (s == "after") return RuleStage::After;
    return RuleStage::Resolve;
}

// --- ecs.* ---

int ecs_create(lua_State* L) {
    auto* host = get_host(L);
    push_entity(L, host->world.registry().create());
    return 1;
}

int ecs_destroy(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity e = check_entity(L, 1);
    if (host->world.registry().valid(e)) {
        host->world.registry().destroy(e);
    }
    return 0;
}

int ecs_valid(lua_State* L) {
    auto* host = get_host(L);
    lua_pushboolean(L, host->world.registry().valid(check_entity(L, 1)) ? 1 : 0);
    return 1;
}

int ecs_set_transform(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity e = check_entity(L, 1);
    const float* v = luaL_checkvector(L, 2);
    if (host->world.registry().valid(e)) {
        host->world.registry().emplace_or_replace<Transform>(e, Transform{Vec3{v[0], v[1], v[2]}});
    }
    return 0;
}

int ecs_get_transform(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity e = check_entity(L, 1);
    if (host->world.registry().valid(e)) {
        if (const auto* tr = host->world.registry().try_get<Transform>(e)) {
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

    host->world.reflection().register_schema(schema);
    const bool ok = host->world.dynamic_storage().register_component(std::move(schema));
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int ecs_set_component(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity e = check_entity(L, 1);
    const char* comp_name = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TTABLE);

    if (!host->world.registry().valid(e)) {
        lua_pushboolean(L, 0);
        return 1;
    }

    const StrId cid{comp_name};
    auto& dyn = host->world.dynamic_storage();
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

    if (!host->world.registry().valid(e)) {
        lua_pushnil(L);
        return 1;
    }

    const StrId cid{comp_name};
    const auto& dyn = host->world.dynamic_storage();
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
    host->world.relations().set_exclusive(src, StrId{rel}, tgt, slot);
    return 0;
}

int ecs_get_relation(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity src = check_entity(L, 1);
    const char* rel = luaL_checkstring(L, 2);
    const StrId slot = lua_isstring(L, 3) ? StrId{lua_tostring(L, 3)} : StrId{};
    const entt::entity tgt = host->world.relations().get_exclusive(src, StrId{rel}, slot);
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
    host->world.relations().add_multi(src, StrId{rel}, tgt);
    return 0;
}

int ecs_query_relations(lua_State* L) {
    auto* host = get_host(L);
    const entt::entity src = check_entity(L, 1);
    const char* rel = luaL_checkstring(L, 2);
    const auto targets = host->world.relations().get_multi(src, StrId{rel});
    lua_createtable(L, static_cast<int>(targets.size()), 0);
    for (usize i = 0; i < targets.size(); ++i) {
        push_entity(L, targets[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

// --- data.* (Factorio Stage 1 PrototypeDb) ---

// A numeric string is still text. Converting keys while iterating would also
// invalidate the key passed to lua_next.
StrView prototype_text(lua_State* state, int index) {
    luaL_checktype(state, index, LUA_TSTRING);
    size_t size{};
    const auto* text = lua_tolstring(state, index, &size);
    if (std::memchr(text, 0, size)) luaL_error(state, "Prototype text contains a null character");
    return {text, size};
}

void read_proto_table(lua_State* L, int idx, PrototypeRecord& rec, bool patch) {
    rec = {};
    lua_pushnil(L);
    while (lua_next(L, idx) != 0) {
        const auto key = prototype_text(L, -2);
        if (patch && (key == "type" || key == "id")) luaL_error(L, "A patch cannot change its prototype identity");
        if (key == "type") {
            rec.category = prototype_text(L, -1);
        } else if (key == "id") {
            rec.id = prototype_text(L, -1);
        } else if (lua_type(L, -1) == LUA_TNUMBER) {
            rec.numbers[Str(key)] = lua_tonumber(L, -1);
        } else if (lua_type(L, -1) == LUA_TSTRING) {
            rec.strings[Str(key)] = prototype_text(L, -1);
        } else if (lua_isboolean(L, -1)) {
            rec.flags[Str(key)] = lua_toboolean(L, -1) != 0;
        } else {
            luaL_error(L, "Expected number, text or boolean for prototype field '%s'", lua_tostring(L, -2));
        }
        lua_pop(L, 1);
    }
}

int data_extend(lua_State* L) {
    auto* host = get_host(L);
    if (host->prototypes.frozen()) luaL_error(L, "Prototype database is frozen");
    // With data:extend(rows), both the receiver and the argument are tables.
    const int tbl_idx = lua_gettop(L);
    if (tbl_idx != 1 && tbl_idx != 2) luaL_error(L, "Expected a prototype array");
    if (tbl_idx == 2) luaL_checktype(L, 1, LUA_TTABLE);
    luaL_checktype(L, tbl_idx, LUA_TTABLE);
    const int n = lua_objlen(L, tbl_idx);
    int rows = 0;
    lua_pushnil(L);
    while (lua_next(L, tbl_idx) != 0) {
        luaL_checktype(L, -2, LUA_TNUMBER);
        const double key = lua_tonumber(L, -2);
        if (key < 1 || key > n || std::trunc(key) != key) luaL_error(L, "Expected a dense prototype array");
        ++rows;
        lua_pop(L, 1);
    }
    if (rows != n) luaL_error(L, "Expected a dense prototype array");
    // A mod can catch a validation error with pcall. Publish only complete batches.
    auto& pending = host->pending_prototypes;
    pending.clear();
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, tbl_idx, i);
        luaL_checktype(L, -1, LUA_TTABLE);
        auto& record = pending.emplace_back();
        read_proto_table(L, lua_gettop(L), record, false);
        if (record.category.empty() || record.id.empty()) luaL_error(L, "Prototype requires a type and id");
        lua_pop(L, 1);
    }
    for (auto& record : pending) host->prototypes.upsert(std::move(record), host->current_mod_id);
    pending.clear();
    return 0;
}

int data_patch(lua_State* L) {
    auto* host = get_host(L);
    if (host->prototypes.frozen()) luaL_error(L, "Prototype database is frozen");
    const int base = lua_isstring(L, 1) ? 1 : 2;
    const auto cat = prototype_text(L, base);
    const auto id = prototype_text(L, base + 1);
    luaL_checktype(L, base + 2, LUA_TTABLE);
    host->pending_prototypes.clear();
    auto& delta = host->pending_prototypes.emplace_back();
    read_proto_table(L, base + 2, delta, true);
    lua_pushboolean(L, host->prototypes.patch(cat, id, delta, host->current_mod_id) ? 1 : 0);
    return 1;
}

int data_remove(lua_State* L) {
    auto* host = get_host(L);
    if (host->prototypes.frozen()) luaL_error(L, "Prototype database is frozen");
    const int base = lua_isstring(L, 1) ? 1 : 2;
    const auto cat = prototype_text(L, base);
    const auto id = prototype_text(L, base + 1);
    lua_pushboolean(L, host->prototypes.remove(cat, id) ? 1 : 0);
    return 1;
}

int data_count(lua_State* L) {
    auto* host = get_host(L);
    const int base = lua_isstring(L, 1) ? 1 : 2;
    if (lua_isstring(L, base)) {
        lua_pushnumber(L, static_cast<double>(host->prototypes.count(lua_tostring(L, base))));
    } else {
        lua_pushnumber(L, static_cast<double>(host->prototypes.total_count()));
    }
    return 1;
}

// --- events.* ---

int events_subscribe(lua_State* L) {
    auto* host = get_host(L);
    const char* name = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);

    if (!host->event_bridge_installed) {
        host->event_bridge_installed = true;
        auto alive = host->alive_token;
        host->world.events().subscribe<LuauNamedEvent>([host, alive](const LuauNamedEvent& ev) {
            if (!alive->load(std::memory_order_acquire) || host->L == nullptr) return;
            const auto it = host->event_handlers.find(ev.name);
            if (it == host->event_handlers.end()) return;
            for (const auto& [mod_id, ref] : it->second) {
                lua_getref(host->L, ref);
                lua_pushnumber(host->L, ev.payload);
                if (host->call_lua_ref(mod_id, ref, 1, 0) != 0) {
                    lua_pop(host->L, 1);
                }
            }
        });
    }

    lua_pushvalue(L, 2);
    const int ref = lua_ref(L, -1);
    lua_pop(L, 1);
    const StrId event_id{name};
    auto& rt = host->mods[host->current_mod_id];
    rt.lua_fn_refs.push_back(ref);
    rt.registered_events.emplace_back(event_id, ref);
    host->event_handlers[event_id].emplace_back(host->current_mod_id, ref);
    return 0;
}

int events_emit(lua_State* L) {
    auto* host = get_host(L);
    const char* name = luaL_checkstring(L, 1);
    const f64 payload = luaL_optnumber(L, 2, 0.0);
    host->world.events().enqueue(LuauNamedEvent{StrId{name}, payload});
    return 0;
}

// --- rules.* ---

int rules_add(lua_State* L) {
    auto* host = get_host(L);
    const char* pipe_name = luaL_checkstring(L, 1);
    const char* rule_name = luaL_checkstring(L, 2);
    const char* stage_str = luaL_checkstring(L, 3);
    const i32 priority = static_cast<i32>(luaL_checkinteger(L, 4));
    luaL_checktype(L, 5, LUA_TFUNCTION);

    lua_pushvalue(L, 5);
    const int fn_ref = lua_ref(L, -1);
    lua_pop(L, 1);

    const StrId pipe_id{pipe_name};
    const StrId rule_id{rule_name};
    const RuleStage stage = parse_rule_stage(stage_str);
    const Str mod_id = host->current_mod_id;
    auto& rt = host->mods[mod_id];
    rt.lua_fn_refs.push_back(fn_ref);

    auto& pipe = host->world.rules().get_or_create<LuauRuleContext>(pipe_id);
    auto alive = host->alive_token;
    RulePipeline<LuauRuleContext>::RuleFn rule_fn = [host, alive, mod_id, fn_ref](LuauRuleContext& ctx,
                                                                                  bool& cancelled) {
        if (!alive->load(std::memory_order_acquire) || host->L == nullptr) return;
        lua_getref(host->L, fn_ref);
        lua_pushnumber(host->L, ctx.value);
        lua_pushboolean(host->L, cancelled ? 1 : 0);
        if (host->call_lua_ref(mod_id, fn_ref, 2, 2) == 0) {
            if (lua_isnumber(host->L, -2)) {
                ctx.value = lua_tonumber(host->L, -2);
            }
            if (lua_isboolean(host->L, -1)) {
                cancelled = lua_toboolean(host->L, -1) != 0;
            }
            lua_pop(host->L, 2);
        } else {
            lua_pop(host->L, 1);
        }
    };
    rt.registered_rules.push_back(LuauHost::Impl::SavedRule{pipe_id, rule_id, stage, priority, rule_fn});
    pipe.add_rule(rule_id, stage, priority, std::move(rule_fn));
    return 0;
}

// --- systems.* ---

int systems_disable(lua_State* L) {
    auto* host = get_host(L);
    const char* name = luaL_checkstring(L, 1);
    lua_pushboolean(L, host->world.scheduler().disable_system(StrId{name}) ? 1 : 0);
    return 1;
}

int systems_enable(lua_State* L) {
    auto* host = get_host(L);
    const char* name = luaL_checkstring(L, 1);
    lua_pushboolean(L, host->world.scheduler().enable_system(StrId{name}) ? 1 : 0);
    return 1;
}

[[nodiscard]] SystemFn make_luau_system_fn(LuauHost::Impl* host, Str mod_id, int fn_ref) {
    auto alive = host->alive_token;
    return [host, alive = std::move(alive), mod_id = std::move(mod_id), fn_ref](entt::registry&, f64 dt) {
        if (!alive->load(std::memory_order_acquire) || host->L == nullptr) return;
        lua_getref(host->L, fn_ref);
        lua_pushnumber(host->L, dt);
        if (host->call_lua_ref(mod_id, fn_ref, 1, 0) != 0) {
            lua_pop(host->L, 1);
        }
    };
}

int systems_replace(lua_State* L) {
    auto* host = get_host(L);
    const char* name = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);

    lua_pushvalue(L, 2);
    const int fn_ref = lua_ref(L, -1);
    lua_pop(L, 1);

    const Str mod_id = host->current_mod_id;
    const StrId sys_id{name};
    auto& rt = host->mods[mod_id];
    rt.lua_fn_refs.push_back(fn_ref);

    SystemFn sys_fn = make_luau_system_fn(host, mod_id, fn_ref);
    const bool ok = host->world.scheduler().replace_system(sys_id, sys_fn);
    if (ok) {
        (void)host->world.scheduler().enable_system(sys_id);
        rt.registered_systems.push_back(LuauHost::Impl::SavedSystem{SimPhase::Sim, sys_id, 0, std::move(sys_fn), true});
    }
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int systems_register(lua_State* L) {
    auto* host = get_host(L);
    const char* phase_str = luaL_checkstring(L, 1);
    const char* name = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    const i32 priority = static_cast<i32>(luaL_optinteger(L, 4, 0));

    lua_pushvalue(L, 3);
    const int fn_ref = lua_ref(L, -1);
    lua_pop(L, 1);

    const Str mod_id = host->current_mod_id;
    const StrId sys_id{name};
    const SimPhase phase = parse_phase(phase_str);
    auto& rt = host->mods[mod_id];
    rt.lua_fn_refs.push_back(fn_ref);

    SystemFn sys_fn = make_luau_system_fn(host, mod_id, fn_ref);
    rt.registered_systems.push_back(LuauHost::Impl::SavedSystem{phase, sys_id, priority, sys_fn, false});
    host->world.scheduler().register_system(phase, sys_id, std::move(sys_fn), priority);
    return 0;
}

// Option declarations are ordered so that links can only target earlier controls.
Str option_text(lua_State* state, cstr key) {
    lua_rawgetfield(state, 1, key);
    if (!lua_isnil(state, -1) && lua_type(state, -1) != LUA_TSTRING) {
        luaL_error(state, "%s must be a string", key);
    }
    Str result = lua_isnil(state, -1) ? "" : lua_tostring(state, -1);
    lua_pop(state, 1);
    return result;
}

i32 option_number(lua_State* state, cstr key, i32 fallback) {
    lua_rawgetfield(state, 1, key);
    i32 result = fallback;
    if (lua_isboolean(state, -1)) {
        result = lua_toboolean(state, -1);
    } else if (!lua_isnil(state, -1)) {
        const f64 n = luaL_checknumber(state, -1);
        if (!std::isfinite(n) || std::trunc(n) != n || n < std::numeric_limits<i32>::min() ||
            n > std::numeric_limits<i32>::max()) {
            luaL_error(state, "Expected integer for %s", key);
        }
        result = static_cast<i32>(n);
    }
    lua_pop(state, 1);
    return result;
}

void read_selection(lua_State* state, LuauOption& option) {
    if (option.kind == LuauOptionKind::Choice) {
        lua_rawgetfield(state, 1, "choices");
        luaL_checktype(state, -1, LUA_TTABLE);
        option.minimum = 1;
        option.maximum = lua_objlen(state, -1);
        for (i32 i = 1; i <= option.maximum; ++i) {
            lua_rawgeti(state, -1, i);
            option.choices.emplace_back(luaL_checkstring(state, -1));
            lua_pop(state, 1);
        }
        lua_pop(state, 1);
    } else if (option.kind != LuauOptionKind::Toggle) {
        option.minimum = option_number(state, "min", 0);
        option.maximum = option_number(state, "max", 100);
        option.step = option_number(state, "step", 1);
    }
    option.initial = option_number(state, "default", option.minimum);
    if (option.step <= 0 || option.initial < option.minimum || option.initial > option.maximum) {
        luaL_error(state, "Invalid range, step or default for %s", option.id.c_str());
    }
}

template <LuauOptionKind Kind> int ui_add(lua_State* state) {
    luaL_checktype(state, 1, LUA_TTABLE);
    auto* host = get_host(state);
    auto& rt = host->mods[host->current_mod_id];
    auto& option = rt.pending_option;
    option = {};
    option.kind = Kind;
    option.id = option_text(state, "id");
    option.label = option_text(state, "label");
    if (option.id.empty() || option.label.empty() ||
        std::ranges::find(rt.options, option.id, &LuauOption::id) != rt.options.end()) {
        luaL_error(state, "Controls need a unique id and a label");
    }

    option.parent = option_text(state, "parent");
    option.visible_when = option_text(state, "visible_when");
    option.equals = option_number(state, "equals", 1);
    if (!option.parent.empty()) {
        const auto page = std::ranges::find(rt.options, option.parent, &LuauOption::id);
        if (page == rt.options.end() || !page->page()) luaL_error(state, "Unknown parent page");
    }
    if (!option.visible_when.empty()) {
        const auto source = std::ranges::find(rt.options, option.visible_when, &LuauOption::id);
        if (source == rt.options.end() || !source->editable()) luaL_error(state, "Invalid visibility source");
    }
    if (option.editable()) read_selection(state, option);

    constexpr bool action = Kind == LuauOptionKind::Action;
    lua_rawgetfield(state, 1, action ? "on_press" : "on_change");
    if (action || !lua_isnil(state, -1)) {
        luaL_checktype(state, -1, LUA_TFUNCTION);
        const int ref = lua_ref(state, -1);
        rt.lua_fn_refs.push_back(ref);
        rt.option_callbacks.emplace(option.id, ref);
    }
    lua_pop(state, 1);
    rt.options.push_back(std::move(option));
    return 0;
}

// --- saves.* (isolated saves.mods[mod_id]) ---

int saves_set(lua_State* L) {
    auto* host = get_host(L);
    const char* key = luaL_checkstring(L, 1);
    const char* val = luaL_checkstring(L, 2);
    auto& rt = host->mods[host->current_mod_id];
    rt.save_kv[key] = val;
    host->persist_single_mod_save(host->current_mod_id, rt);
    return 0;
}

int saves_get(lua_State* L) {
    auto* host = get_host(L);
    const char* key = luaL_checkstring(L, 1);
    const auto& rt = host->mods[host->current_mod_id];
    const auto it = rt.save_kv.find(key);
    if (it == rt.save_kv.end()) {
        lua_pushnil(L);
    } else {
        lua_pushlstring(L, it->second.data(), it->second.size());
    }
    return 1;
}

template <core::LogLevel Level> int mod_log_fn(lua_State* L) {
    size_t len = 0;
    const char* msg = luaL_checklstring(L, 1, &len);
    core::log_emit(core::LogChannel::Mods, Level, StrView{msg, len});
    return 0;
}

void push_lib_table(lua_State* L, LuauHost::Impl* host, const char* global_name,
                    std::initializer_list<std::pair<const char*, lua_CFunction>> funcs) {
    lua_newtable(L);
    for (const auto& [fname, fn] : funcs) {
        lua_pushlightuserdata(L, host);
        lua_pushcclosure(L, fn, fname, 1);
        lua_setfield(L, -2, fname);
    }
    lua_setglobal(L, global_name);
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

    push_lib_table(L, host, "data",
                   {
                       {"extend", &data_extend},
                       {"patch", &data_patch},
                       {"remove", &data_remove},
                       {"count", &data_count},
                   });

    push_lib_table(L, host, "events",
                   {
                       {"subscribe", &events_subscribe},
                       {"emit", &events_emit},
                   });

    push_lib_table(L, host, "rules",
                   {
                       {"add", &rules_add},
                   });

    push_lib_table(L, host, "systems",
                   {
                       {"disable", &systems_disable},
                       {"enable", &systems_enable},
                       {"replace", &systems_replace},
                       {"register", &systems_register},
                   });

    push_lib_table(L, host, "ui",
                   {
                       {"toggle", &ui_add<LuauOptionKind::Toggle>},
                       {"int", &ui_add<LuauOptionKind::Integer>},
                       {"slider", &ui_add<LuauOptionKind::Slider>},
                       {"choice", &ui_add<LuauOptionKind::Choice>},
                       {"action", &ui_add<LuauOptionKind::Action>},
                       {"submenu", &ui_add<LuauOptionKind::Submenu>},
                       {"section", &ui_add<LuauOptionKind::Section>},
                   });

    push_lib_table(L, host, "saves",
                   {
                       {"set", &saves_set},
                       {"get", &saves_get},
                   });

    push_lib_table(L, host, "log",
                   {
                       {"trace", &mod_log_fn<core::LogLevel::Trace>},
                       {"debug", &mod_log_fn<core::LogLevel::Debug>},
                       {"info", &mod_log_fn<core::LogLevel::Info>},
                       {"warn", &mod_log_fn<core::LogLevel::Warn>},
                       {"error", &mod_log_fn<core::LogLevel::Error>},
                   });
}

} // namespace engine::sim
