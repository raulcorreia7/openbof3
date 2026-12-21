#pragma once

// Runtime reflection (entt::meta + SchemaDesc) and schema-migrating DynamicPodStorage.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <ankerl/unordered_dense.h>
#include <entt/entity/entity.hpp>
#include <entt/meta/context.hpp>
#include <entt/meta/factory.hpp>
#include <entt/meta/meta.hpp>
#include <entt/meta/resolve.hpp>
#include <vector>

namespace engine::sim {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrId;
using engine::core::StrView;
using engine::core::TextId;

enum class FieldKind : u8 {
    Bool = 0,
    I32,
    I64,
    U32,
    U64,
    F32,
    F64,
    StrId,
    TextId,
    Entity,
    Vec3,
    Quat,
    Bytes,
};

struct FieldDesc {
    Str name;
    StrId id{};
    usize offset = 0;
    usize size = 0;
    FieldKind kind = FieldKind::Bytes;
};

struct SchemaDesc {
    StrId type_id{};
    Str name;
    usize size = 0;
    usize align = 1;
    u64 layout_hash = 0;
    std::vector<FieldDesc> fields;
};

[[nodiscard]] u64 compute_schema_hash(const SchemaDesc& schema) noexcept;

// Pairs entt::meta_factory<T>(ctx) with deterministic SchemaDesc metadata & JSON/binary field IO.
class ReflectionCatalog {
public:
    explicit ReflectionCatalog(entt::meta_ctx& ctx) noexcept : ctx_(ctx) {}

    template <class T> entt::meta_factory<T> register_type(StrId type_id, cstr name, SchemaDesc schema) {
        schema.type_id = type_id;
        if (schema.name.empty() && name != nullptr) schema.name = name;
        if (schema.size == 0) schema.size = sizeof(T);
        if (schema.align == 0) schema.align = alignof(T);
        for (FieldDesc& f : schema.fields) {
            if (f.id.empty()) f.id = StrId{f.name};
        }
        schema.layout_hash = compute_schema_hash(schema);
        schemas_.insert_or_assign(type_id, std::move(schema));
        return entt::meta_factory<T>{ctx_}.type(type_id.hash, name);
    }

    void register_schema(SchemaDesc schema);
    void unregister_type(StrId type_id);

    [[nodiscard]] const SchemaDesc* find(StrId type_id) const noexcept;
    [[nodiscard]] std::vector<const SchemaDesc*> all_schemas() const;
    [[nodiscard]] entt::meta_ctx& context() noexcept { return ctx_; }
    [[nodiscard]] const entt::meta_ctx& context() const noexcept { return ctx_; }

    [[nodiscard]] static bool read_field_bytes(const SchemaDesc& schema, StrId field_id, const void* instance,
                                               MutByteSpan out) noexcept;
    [[nodiscard]] static bool write_field_bytes(const SchemaDesc& schema, StrId field_id, void* instance,
                                                ByteSpan in) noexcept;

    [[nodiscard]] static std::vector<byte> serialize_binary(const SchemaDesc& schema, const void* instance);
    [[nodiscard]] static bool deserialize_binary(const SchemaDesc& schema, ByteSpan data, void* instance) noexcept;

    [[nodiscard]] static Str serialize_json(const SchemaDesc& schema, const void* instance);
    [[nodiscard]] static bool deserialize_json(const SchemaDesc& schema, StrView json, void* instance);

private:
    entt::meta_ctx& ctx_;
    ankerl::unordered_dense::map<StrId, SchemaDesc> schemas_;
};

// Entity-indexed raw-byte sparse set keyed by StrId + SchemaDesc with live field-by-field schema migration.
class DynamicPodStorage {
public:
    DynamicPodStorage() = default;

    struct Layout {
        SchemaDesc schema;
        [[nodiscard]] const FieldDesc* find(StrView name) const noexcept {
            if (!by_name.empty()) {
                const auto it = by_name.find(StrId{name});
                if (it == by_name.end()) return nullptr;
                const auto& field = schema.fields[it->second];
                if (field.name == name) return &field;
            }
            for (const auto& field : schema.fields)
                if (field.name == name) return &field;
            return nullptr;
        }

    private:
        friend class DynamicPodStorage;
        ankerl::unordered_dense::map<StrId, usize> by_name;
        bool prepare();
    };

    bool register_component(SchemaDesc schema);
    [[nodiscard]] const Layout* layout(StrId type_id) const noexcept;
    [[nodiscard]] const SchemaDesc* schema(StrId type_id) const noexcept;
    [[nodiscard]] std::vector<StrId> component_ids() const;

    void* emplace(StrId type_id, entt::entity entity, ByteSpan initial_bytes = {});
    [[nodiscard]] void* get(StrId type_id, entt::entity entity) noexcept;
    [[nodiscard]] const void* get(StrId type_id, entt::entity entity) const noexcept;
    [[nodiscard]] bool has(StrId type_id, entt::entity entity) const noexcept;
    bool remove(StrId type_id, entt::entity entity) noexcept;

    void on_entity_destroyed(entt::entity entity) noexcept;

    // Migrates all live entity records for `type_id` to `new_schema`, matching fields by name/kind/size.
    bool migrate_schema(StrId type_id, SchemaDesc new_schema);

    [[nodiscard]] usize count(StrId type_id) const noexcept;
    [[nodiscard]] std::vector<entt::entity> entities(StrId type_id) const;

    void clear();

private:
    struct Pool {
        Layout layout;
        std::vector<entt::entity> dense_entities;
        std::vector<byte> dense_bytes;
        ankerl::unordered_dense::map<entt::entity, usize> sparse_index;
    };

    static bool remove_from_pool(Pool& pool, entt::entity entity) noexcept;

    ankerl::unordered_dense::segmented_map<StrId, Pool> pools_;
};

} // namespace engine::sim
