#include "luau_values.hpp"

#include <algorithm>
#include <cstring>

namespace sim {
namespace {

struct FieldType {
    StrView name;
    FieldKind kind;
    usize size;
};

constexpr FieldType kTypes[]{
    {"bool", FieldKind::Bool, sizeof(u8)},
    {"i32", FieldKind::I32, sizeof(i32)},
    {"i64", FieldKind::I64, sizeof(i64)},
    {"u32", FieldKind::U32, sizeof(u32)},
    {"u64", FieldKind::U64, sizeof(u64)},
    {"f32", FieldKind::F32, sizeof(f32)},
    {"f64", FieldKind::F64, sizeof(f64)},
    {"strid", FieldKind::StrID, sizeof(u64)},
    {"entity", FieldKind::Entity, sizeof(EntityIntegral)},
    {"vec3", FieldKind::Vec3, sizeof(Vec3)},
};

StrView Text(lua_State* state, int index) {
    usize length{};
    const auto* data = lua_tolstring(state, index, &length);
    return {data, length};
}

const FieldType* FieldType(StrView name) {
    const auto* found = std::ranges::find(kTypes, name, &FieldType::name);
    return found == std::end(kTypes) ? nullptr : found;
}

usize ValidateFields(lua_State* state) {
    usize count = 0;
    for (int i = 0; (i = lua_rawiter(state, 2, i)) >= 0;) {
        (void)CheckedName(state, -2);
        if (!FieldType(CheckedName(state, -1))) luaL_error(state, "Unknown component field type");
        lua_pop(state, 2);
        ++count;
    }
    return count;
}

constexpr usize kSchemaAlignBytes = 8;
constexpr usize kSchemaAlignMask = kSchemaAlignBytes - 1;
constexpr int kPatchTableArgIndex = 3;

SchemaDesc BuildSchema(lua_State* state, StrView name, usize count) {
    SchemaDesc schema{};
    schema.type_id = StrID{name};
    schema.name = name;
    schema.align = kSchemaAlignBytes;
    schema.fields.reserve(count);
    for (int i = 0; (i = lua_rawiter(state, 2, i)) >= 0;) {
        const auto key = Text(state, -2);
        const auto& type = *FieldType(Text(state, -1));
        schema.fields.push_back({Str{key}, StrID{key}, 0, type.size, type.kind});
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
    schema.size = offset ? (offset + kSchemaAlignMask) & ~kSchemaAlignMask : schema.align;
    schema.layout_hash = ComputeSchemaHash(schema);
    return schema;
}

template <class T> bool WriteValue(MutByteSpan bytes, const T& value) {
    if (bytes.size() != sizeof(T)) return false;
    std::memcpy(bytes.data(), &value, sizeof(T));
    return true;
}

template <class T> bool WriteNumber(lua_State* state, MutByteSpan bytes) {
    T value{};
    return ReadNumber(state, -1, value) && WriteValue(bytes, value);
}

bool WriteField(lua_State* state, FieldKind kind, MutByteSpan bytes) {
    switch (kind) {
    case FieldKind::Bool:
        return lua_isboolean(state, -1) && WriteValue(bytes, static_cast<u8>(lua_toboolean(state, -1)));
    case FieldKind::I32:
        return WriteNumber<i32>(state, bytes);
    case FieldKind::I64:
        return WriteNumber<i64>(state, bytes);
    case FieldKind::U32:
        return WriteNumber<u32>(state, bytes);
    case FieldKind::U64:
    case FieldKind::StrID:
    case FieldKind::TextID:
        return WriteNumber<u64>(state, bytes);
    case FieldKind::F32:
        return WriteNumber<f32>(state, bytes);
    case FieldKind::F64:
        return WriteNumber<f64>(state, bytes);
    case FieldKind::Entity:
        return WriteNumber<EntityIntegral>(state, bytes);
    case FieldKind::Vec3: {
        const auto* v = lua_tovector(state, -1);
        return FiniteVector(v) && WriteValue(bytes, Vec3{v[0], v[1], v[2]});
    }
    default:
        return false;
    }
}

template <class T> T ReadValue(ByteSpan bytes) {
    T value{};
    if (bytes.size() == sizeof(T)) std::memcpy(&value, bytes.data(), sizeof(T));
    return value;
}

void PushField(lua_State* state, FieldKind kind, ByteSpan bytes) {
    switch (kind) {
    case FieldKind::Bool:
        lua_pushboolean(state, ReadValue<u8>(bytes) != 0);
        break;
    case FieldKind::I32:
        lua_pushnumber(state, ReadValue<i32>(bytes));
        break;
    case FieldKind::I64:
        lua_pushnumber(state, static_cast<f64>(ReadValue<i64>(bytes)));
        break;
    case FieldKind::U32:
        lua_pushnumber(state, ReadValue<u32>(bytes));
        break;
    case FieldKind::U64:
    case FieldKind::StrID:
    case FieldKind::TextID:
        lua_pushnumber(state, static_cast<f64>(ReadValue<u64>(bytes)));
        break;
    case FieldKind::F32:
        lua_pushnumber(state, ReadValue<f32>(bytes));
        break;
    case FieldKind::F64:
        lua_pushnumber(state, ReadValue<f64>(bytes));
        break;
    case FieldKind::Entity:
        lua_pushnumber(state, static_cast<f64>(ReadValue<EntityIntegral>(bytes)));
        break;
    case FieldKind::Vec3: {
        const auto v = ReadValue<Vec3>(bytes);
        lua_pushvector(state, v.x, v.y, v.z);
        break;
    }
    default:
        lua_pushnil(state);
        break;
    }
}

bool ApplyPatch(lua_State* state, const DynamicPodStorage::Layout& layout, MutByteSpan patch) {
    // Raw iteration excludes __index and reads only the keys supplied by the script.
    for (int i = 0; (i = lua_rawiter(state, kPatchTableArgIndex, i)) >= 0;) {
        if (lua_type(state, -2) != LUA_TSTRING) {
            lua_pop(state, 2);
            return false;
        }
        const auto key = Text(state, -2);
        const auto* field = layout.find(key);
        const bool ok = field != nullptr && WriteField(state, field->kind, patch.subspan(field->offset, field->size));
        lua_pop(state, 2);
        if (!ok) return false;
    }
    return true;
}

bool SetComponent(lua_State* state, LuauHost::Impl& host, entt::entity entity, StrID id) {
    if (!host.Valid(entity)) return false;
    auto& storage = host.Storage();
    const auto* layout = storage.FindLayout(id);
    if (!layout) return false;
    const auto size = layout->schema.size;
    auto& patch = host.component_patch;
    patch.resize(size);
    void* current = storage.get(id, entity);
    if (current)
        std::memcpy(patch.data(), current, size);
    else
        std::ranges::fill(patch, byte{});
    if (!ApplyPatch(state, *layout, patch)) return false;
    if (!current) return storage.emplace(id, entity, patch) != nullptr;
    std::memcpy(current, patch.data(), size);
    return true;
}

} // namespace

int EcsDefineComponent(lua_State* state) {
    auto& host = *GetHost(state);
    const auto name = CheckedName(state, 1);
    luaL_checktype(state, 2, LUA_TTABLE);
    const auto count = ValidateFields(state);
    const StrID id{name};
    if (host.Storage().FindSchema(id) || host.world.Reflection().find(id)) {
        lua_pushboolean(state, 0);
        return 1;
    }
    auto schema = BuildSchema(state, name, count);
    const bool ok = host.Storage().RegisterComponent(schema);
    if (ok) {
        host.component_patch.reserve(schema.size);
        if (host.pending)
            host.pending->schemas.push_back(id);
        else
            host.world.Reflection().RegisterSchema(std::move(schema));
    }
    lua_pushboolean(state, ok);
    return 1;
}

int EcsSetComponent(lua_State* state) {
    const auto entity = CheckEntity(state, 1);
    const StrID id{CheckedName(state, 2)};
    luaL_checktype(state, kPatchTableArgIndex, LUA_TTABLE);
    lua_pushboolean(state, SetComponent(state, *GetHost(state), entity, id));
    return 1;
}

int EcsGetComponent(lua_State* state) {
    auto& host = *GetHost(state);
    const auto entity = CheckEntity(state, 1);
    const StrID id{CheckedName(state, 2)};
    const auto* ptr = host.Valid(entity) ? host.Storage().get(id, entity) : nullptr;
    if (!ptr) {
        lua_pushnil(state);
        return 1;
    }
    const auto& schema = *host.Storage().FindSchema(id);
    const ByteSpan bytes{static_cast<const byte*>(ptr), schema.size};
    lua_createtable(state, 0, static_cast<int>(schema.fields.size()));
    for (const auto& field : schema.fields) {
        PushField(state, field.kind, bytes.subspan(field.offset, field.size));
        lua_setfield(state, -2, field.name.c_str());
    }
    return 1;
}

} // namespace sim
