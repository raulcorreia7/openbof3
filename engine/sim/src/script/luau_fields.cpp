#include "luau_values.hpp"

#include <algorithm>
#include <cstring>

namespace engine::sim {
namespace {

struct FieldType {
    StrView name;
    FieldKind kind;
    usize size;
};

constexpr FieldType types[]{
    {"bool", FieldKind::Bool, sizeof(u8)},
    {"i32", FieldKind::I32, sizeof(i32)},
    {"i64", FieldKind::I64, sizeof(i64)},
    {"u32", FieldKind::U32, sizeof(u32)},
    {"u64", FieldKind::U64, sizeof(u64)},
    {"f32", FieldKind::F32, sizeof(f32)},
    {"f64", FieldKind::F64, sizeof(f64)},
    {"strid", FieldKind::StrId, sizeof(u64)},
    {"entity", FieldKind::Entity, sizeof(EntityIntegral)},
    {"vec3", FieldKind::Vec3, sizeof(Vec3)},
};

StrView text(lua_State* state, int index) {
    usize length{};
    const auto* data = lua_tolstring(state, index, &length);
    return {data, length};
}

const FieldType* field_type(StrView name) {
    const auto* found = std::ranges::find(types, name, &FieldType::name);
    return found == std::end(types) ? nullptr : found;
}

usize validate_fields(lua_State* state) {
    usize count = 0;
    for (int i = 0; (i = lua_rawiter(state, 2, i)) >= 0;) {
        (void)checked_name(state, -2);
        if (!field_type(checked_name(state, -1))) luaL_error(state, "Unknown component field type");
        lua_pop(state, 2);
        ++count;
    }
    return count;
}

SchemaDesc build_schema(lua_State* state, StrView name, usize count) {
    SchemaDesc schema{};
    schema.type_id = StrId{name};
    schema.name = name;
    schema.align = 8;
    schema.fields.reserve(count);
    for (int i = 0; (i = lua_rawiter(state, 2, i)) >= 0;) {
        const auto key = text(state, -2);
        const auto& type = *field_type(text(state, -1));
        schema.fields.push_back({Str{key}, StrId{key}, 0, type.size, type.kind});
        lua_pop(state, 2);
    }
    // Table traversal order must not affect layout or snapshot hashes.
    std::ranges::sort(schema.fields, {}, &FieldDesc::name);
    usize offset = 0;
    for (auto& field : schema.fields) {
        const usize align = std::min(field.size, schema.align);
        field.offset = (offset + align - 1) & ~(align - 1);
        offset = field.offset + field.size;
    }
    schema.size = offset ? (offset + 7) & ~usize{7} : schema.align;
    schema.layout_hash = compute_schema_hash(schema);
    return schema;
}

template <class T> bool write_value(MutByteSpan bytes, const T& value) {
    if (bytes.size() != sizeof(T)) return false;
    std::memcpy(bytes.data(), &value, sizeof(T));
    return true;
}

template <class T> bool write_number(lua_State* state, MutByteSpan bytes) {
    T value{};
    return read_number(state, -1, value) && write_value(bytes, value);
}

bool write_field(lua_State* state, FieldKind kind, MutByteSpan bytes) {
    switch (kind) {
    case FieldKind::Bool:
        return lua_isboolean(state, -1) && write_value(bytes, static_cast<u8>(lua_toboolean(state, -1)));
    case FieldKind::I32:
        return write_number<i32>(state, bytes);
    case FieldKind::I64:
        return write_number<i64>(state, bytes);
    case FieldKind::U32:
        return write_number<u32>(state, bytes);
    case FieldKind::U64:
    case FieldKind::StrId:
    case FieldKind::TextId:
        return write_number<u64>(state, bytes);
    case FieldKind::F32:
        return write_number<f32>(state, bytes);
    case FieldKind::F64:
        return write_number<f64>(state, bytes);
    case FieldKind::Entity:
        return write_number<EntityIntegral>(state, bytes);
    case FieldKind::Vec3: {
        const auto* v = lua_tovector(state, -1);
        return finite_vector(v) && write_value(bytes, Vec3{v[0], v[1], v[2]});
    }
    default:
        return false;
    }
}

template <class T> T read_value(ByteSpan bytes) {
    T value{};
    if (bytes.size() == sizeof(T)) std::memcpy(&value, bytes.data(), sizeof(T));
    return value;
}

void push_field(lua_State* state, FieldKind kind, ByteSpan bytes) {
    switch (kind) {
    case FieldKind::Bool:
        lua_pushboolean(state, read_value<u8>(bytes) != 0);
        break;
    case FieldKind::I32:
        lua_pushnumber(state, read_value<i32>(bytes));
        break;
    case FieldKind::I64:
        lua_pushnumber(state, static_cast<f64>(read_value<i64>(bytes)));
        break;
    case FieldKind::U32:
        lua_pushnumber(state, read_value<u32>(bytes));
        break;
    case FieldKind::U64:
    case FieldKind::StrId:
    case FieldKind::TextId:
        lua_pushnumber(state, static_cast<f64>(read_value<u64>(bytes)));
        break;
    case FieldKind::F32:
        lua_pushnumber(state, read_value<f32>(bytes));
        break;
    case FieldKind::F64:
        lua_pushnumber(state, read_value<f64>(bytes));
        break;
    case FieldKind::Entity:
        lua_pushnumber(state, static_cast<f64>(read_value<EntityIntegral>(bytes)));
        break;
    case FieldKind::Vec3: {
        const auto v = read_value<Vec3>(bytes);
        lua_pushvector(state, v.x, v.y, v.z);
        break;
    }
    default:
        lua_pushnil(state);
        break;
    }
}

bool apply_patch(lua_State* state, const DynamicPodStorage::Layout& layout, MutByteSpan patch) {
    // Raw iteration excludes __index and reads only the keys supplied by the script.
    for (int i = 0; (i = lua_rawiter(state, 3, i)) >= 0;) {
        if (lua_type(state, -2) != LUA_TSTRING) {
            lua_pop(state, 2);
            return false;
        }
        const auto key = text(state, -2);
        const auto* field = layout.find(key);
        const bool ok = field != nullptr && write_field(state, field->kind, patch.subspan(field->offset, field->size));
        lua_pop(state, 2);
        if (!ok) return false;
    }
    return true;
}

bool set_component(lua_State* state, LuauHost::Impl& host, entt::entity entity, StrId id) {
    if (!host.valid(entity)) return false;
    auto& storage = host.storage();
    const auto* layout = storage.layout(id);
    if (!layout) return false;
    const auto size = layout->schema.size;
    auto& patch = host.component_patch;
    patch.resize(size);
    void* current = storage.get(id, entity);
    if (current)
        std::memcpy(patch.data(), current, size);
    else
        std::ranges::fill(patch, byte{});
    if (!apply_patch(state, *layout, patch)) return false;
    if (!current) return storage.emplace(id, entity, patch) != nullptr;
    std::memcpy(current, patch.data(), size);
    return true;
}

} // namespace

int ecs_define_component(lua_State* state) {
    auto& host = *get_host(state);
    const auto name = checked_name(state, 1);
    luaL_checktype(state, 2, LUA_TTABLE);
    const auto count = validate_fields(state);
    const StrId id{name};
    if (host.storage().schema(id) || host.world.reflection().find(id)) {
        lua_pushboolean(state, 0);
        return 1;
    }
    auto schema = build_schema(state, name, count);
    const bool ok = host.storage().register_component(schema);
    if (ok) {
        host.component_patch.reserve(schema.size);
        if (host.pending)
            host.pending->schemas.push_back(id);
        else
            host.world.reflection().register_schema(std::move(schema));
    }
    lua_pushboolean(state, ok);
    return 1;
}

int ecs_set_component(lua_State* state) {
    const auto entity = check_entity(state, 1);
    const StrId id{checked_name(state, 2)};
    luaL_checktype(state, 3, LUA_TTABLE);
    lua_pushboolean(state, set_component(state, *get_host(state), entity, id));
    return 1;
}

int ecs_get_component(lua_State* state) {
    auto& host = *get_host(state);
    const auto entity = check_entity(state, 1);
    const StrId id{checked_name(state, 2)};
    const auto* ptr = host.valid(entity) ? host.storage().get(id, entity) : nullptr;
    if (!ptr) {
        lua_pushnil(state);
        return 1;
    }
    const auto& schema = *host.storage().schema(id);
    const ByteSpan bytes{static_cast<const byte*>(ptr), schema.size};
    lua_createtable(state, 0, static_cast<int>(schema.fields.size()));
    for (const auto& field : schema.fields) {
        push_field(state, field.kind, bytes.subspan(field.offset, field.size));
        lua_setfield(state, -2, field.name.c_str());
    }
    return 1;
}

} // namespace engine::sim
