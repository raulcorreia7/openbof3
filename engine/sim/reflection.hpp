#pragma once

// Runtime reflection (SchemaDesc) and schema-migrating DynamicPodStorage.

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/entity_store.hpp>

#include <ankerl/unordered_dense.h>
#include <vector>

namespace sim {

using core::byte;
using core::ByteSpan;
using core::cstr;
using core::MutByteSpan;
using core::Quat;
using core::Str;
using core::StrID;
using core::StrView;
using core::TextID;
using core::u64;
using core::u8;
using core::usize;
using core::Vec3;

enum class FieldKind : u8 {
    Bool = 0,
    I32,
    I64,
    U32,
    U64,
    F32,
    F64,
    StrID,
    TextID,
    Entity,
    Vec3,
    Quat,
    Bytes,
};

struct FieldDesc {
    Str name;
    StrID id{};
    usize offset = 0;
    usize size = 0;
    FieldKind kind = FieldKind::Bytes;
};

struct SchemaDesc {
    StrID type_id{};
    Str name;
    usize size = 0;
    usize align = 1;
    u64 layout_hash = 0;
    std::vector<FieldDesc> fields;
};

[[nodiscard]] u64 ComputeSchemaHash(const SchemaDesc& schema) noexcept;

// Deterministic SchemaDesc metadata and JSON/binary field IO.
class ReflectionCatalog {
public:
    ReflectionCatalog() = default;

    template <class T> void RegisterType(StrID type_id, cstr name, SchemaDesc schema) {
        schema.type_id = type_id;
        if (schema.name.empty() && name != nullptr) schema.name = name;
        if (schema.size == 0) schema.size = sizeof(T);
        if (schema.align == 0) schema.align = alignof(T);
        for (FieldDesc& f : schema.fields) {
            if (f.id.empty()) f.id = StrID{f.name};
        }
        schema.layout_hash = ComputeSchemaHash(schema);
        m_schemas.insert_or_assign(type_id, std::move(schema));
    }

    void RegisterSchema(SchemaDesc schema);
    void UnregisterType(StrID type_id);

    [[nodiscard]] const SchemaDesc* find(StrID type_id) const noexcept;
    [[nodiscard]] std::vector<const SchemaDesc*> AllSchemas() const;

    [[nodiscard]] static bool ReadFieldBytes(const SchemaDesc& schema, StrID field_id, const void* instance,
                                             MutByteSpan out) noexcept;
    [[nodiscard]] static bool WriteFieldBytes(const SchemaDesc& schema, StrID field_id, void* instance,
                                              ByteSpan in) noexcept;

    [[nodiscard]] static std::vector<byte> SerializeBinary(const SchemaDesc& schema, const void* instance);
    [[nodiscard]] static bool DeserializeBinary(const SchemaDesc& schema, ByteSpan data, void* instance) noexcept;

    [[nodiscard]] static Str SerializeJson(const SchemaDesc& schema, const void* instance);
    [[nodiscard]] static bool DeserializeJson(const SchemaDesc& schema, StrView json, void* instance);

private:
    ankerl::unordered_dense::map<StrID, SchemaDesc> m_schemas;
};

// Entity-indexed raw-byte sparse set keyed by StrID + SchemaDesc with live field-by-field schema migration.
class DynamicPodStorage {
public:
    DynamicPodStorage() = default;

    struct Layout {
        SchemaDesc schema;
        [[nodiscard]] const FieldDesc* find(StrView name) const noexcept {
            if (!m_by_name.empty()) {
                const auto it = m_by_name.find(StrID{name});
                if (it == m_by_name.end()) return nullptr;
                const auto& field = schema.fields[it->second];
                if (field.name == name) return &field;
            }
            for (const auto& field : schema.fields)
                if (field.name == name) return &field;
            return nullptr;
        }

    private:
        friend class DynamicPodStorage;
        ankerl::unordered_dense::map<StrID, usize> m_by_name;
        bool Prepare();
    };

    bool RegisterComponent(SchemaDesc schema);
    [[nodiscard]] const Layout* FindLayout(StrID type_id) const noexcept;
    [[nodiscard]] const SchemaDesc* FindSchema(StrID type_id) const noexcept;
    [[nodiscard]] std::vector<StrID> ComponentIds() const;

    void* emplace(StrID type_id, Entity entity, ByteSpan initial_bytes = {});
    [[nodiscard]] void* get(StrID type_id, Entity entity) noexcept;
    [[nodiscard]] const void* get(StrID type_id, Entity entity) const noexcept;
    [[nodiscard]] bool Has(StrID type_id, Entity entity) const noexcept;
    bool Remove(StrID type_id, Entity entity) noexcept;

    void OnEntityDestroyed(Entity entity) noexcept;

    // Migrates all live entity records for `type_id` to `new_schema`, matching fields by name/kind/size.
    bool MigrateSchema(StrID type_id, SchemaDesc new_schema);

    [[nodiscard]] usize Count(StrID type_id) const noexcept;
    [[nodiscard]] std::vector<Entity> Entities(StrID type_id) const;

    void clear();

private:
    struct Pool {
        Layout layout;
        std::vector<Entity> entities;
        ankerl::unordered_dense::map<Entity, usize> sparse;
        std::vector<byte> dense_bytes;
    };

    static bool RemoveFromPool(Pool& pool, Entity entity) noexcept;

    ankerl::unordered_dense::segmented_map<StrID, Pool> m_pools;
    ankerl::unordered_dense::map<Entity, usize> m_attached_counts;
};

} // namespace sim
