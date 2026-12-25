#pragma once

// Runtime reflection (entt::meta + SchemaDesc) and schema-migrating DynamicPodStorage.

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <entt/entity/entity.hpp>
#include <entt/entity/sparse_set.hpp>
#include <entt/meta/context.hpp>
#include <entt/meta/factory.hpp>
#include <entt/meta/meta.hpp>
#include <entt/meta/resolve.hpp>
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

// Pairs entt::meta_factory<T>(ctx) with deterministic SchemaDesc metadata & JSON/binary field IO.
class ReflectionCatalog {
public:
    explicit ReflectionCatalog(entt::meta_ctx& ctx) noexcept : m_ctx(ctx) {}

    template <class T> entt::meta_factory<T> RegisterType(StrID type_id, cstr name, SchemaDesc schema) {
        schema.type_id = type_id;
        if (schema.name.empty() && name != nullptr) schema.name = name;
        if (schema.size == 0) schema.size = sizeof(T);
        if (schema.align == 0) schema.align = alignof(T);
        for (FieldDesc& f : schema.fields) {
            if (f.id.empty()) f.id = StrID{f.name};
        }
        schema.layout_hash = ComputeSchemaHash(schema);
        m_schemas.insert_or_assign(type_id, std::move(schema));
        return entt::meta_factory<T>{m_ctx}.type(type_id.hash, name);
    }

    void RegisterSchema(SchemaDesc schema);
    void UnregisterType(StrID type_id);

    [[nodiscard]] const SchemaDesc* find(StrID type_id) const noexcept;
    [[nodiscard]] std::vector<const SchemaDesc*> AllSchemas() const;
    [[nodiscard]] entt::meta_ctx& Context() noexcept { return m_ctx; }
    [[nodiscard]] const entt::meta_ctx& Context() const noexcept { return m_ctx; }

    [[nodiscard]] static bool ReadFieldBytes(const SchemaDesc& schema, StrID field_id, const void* instance,
                                             MutByteSpan out) noexcept;
    [[nodiscard]] static bool WriteFieldBytes(const SchemaDesc& schema, StrID field_id, void* instance,
                                              ByteSpan in) noexcept;

    [[nodiscard]] static std::vector<byte> SerializeBinary(const SchemaDesc& schema, const void* instance);
    [[nodiscard]] static bool DeserializeBinary(const SchemaDesc& schema, ByteSpan data, void* instance) noexcept;

    [[nodiscard]] static Str SerializeJson(const SchemaDesc& schema, const void* instance);
    [[nodiscard]] static bool DeserializeJson(const SchemaDesc& schema, StrView json, void* instance);

private:
    entt::meta_ctx& m_ctx;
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

    void* emplace(StrID type_id, entt::entity entity, ByteSpan initial_bytes = {});
    [[nodiscard]] void* get(StrID type_id, entt::entity entity) noexcept;
    [[nodiscard]] const void* get(StrID type_id, entt::entity entity) const noexcept;
    [[nodiscard]] bool Has(StrID type_id, entt::entity entity) const noexcept;
    bool Remove(StrID type_id, entt::entity entity) noexcept;

    void OnEntityDestroyed(entt::entity entity) noexcept;

    // Migrates all live entity records for `type_id` to `new_schema`, matching fields by name/kind/size.
    bool MigrateSchema(StrID type_id, SchemaDesc new_schema);

    [[nodiscard]] usize Count(StrID type_id) const noexcept;
    [[nodiscard]] std::vector<entt::entity> Entities(StrID type_id) const;

    void clear();

private:
    struct Pool {
        Layout layout;
        entt::sparse_set entities{entt::deletion_policy::swap_and_pop};
        std::vector<byte> dense_bytes;

        Pool() = default;
        Pool(Pool&&) noexcept = default;
        Pool& operator=(Pool&&) noexcept = default;
        Pool(const Pool& other) : layout(other.layout), dense_bytes(other.dense_bytes) {
            entities.reserve(other.entities.size());
            entities.push(other.entities.data(), other.entities.data() + other.entities.size());
        }
        Pool& operator=(const Pool& other) {
            if (this == &other) return *this;
            Pool copy(other);
            *this = std::move(copy);
            return *this;
        }
    };

    static bool RemoveFromPool(Pool& pool, entt::entity entity) noexcept;

    ankerl::unordered_dense::segmented_map<StrID, Pool> m_pools;
    ankerl::unordered_dense::map<entt::entity, usize> m_attached_counts;
};

} // namespace sim
