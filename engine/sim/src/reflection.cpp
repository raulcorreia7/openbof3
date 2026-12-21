#include <engine/sim/reflection.hpp>
#include <foundation/base/hash.hpp>

#include <cstring>

namespace engine::sim {

namespace {

constexpr void hash_mix_u64(u64& h, u64 v) noexcept {
    h = foundation::base::fnv1a64_mix_u64(h, v);
}

} // namespace

u64 compute_schema_hash(const SchemaDesc& schema) noexcept {
    u64 h = foundation::base::fnv1a64_offset_basis;
    hash_mix_u64(h, schema.type_id.hash);
    hash_mix_u64(h, static_cast<u64>(schema.size));
    hash_mix_u64(h, static_cast<u64>(schema.align));
    for (const FieldDesc& f : schema.fields) {
        hash_mix_u64(h, core::hash_str64(f.name));
        hash_mix_u64(h, static_cast<u64>(f.offset));
        hash_mix_u64(h, static_cast<u64>(f.size));
        hash_mix_u64(h, static_cast<u64>(f.kind));
    }
    return h;
}

void ReflectionCatalog::register_schema(SchemaDesc schema) {
    if (schema.type_id.empty()) schema.type_id = StrId{schema.name};
    for (FieldDesc& f : schema.fields) {
        if (f.id.empty()) f.id = StrId{f.name};
        if (f.offset > schema.size || f.size > schema.size - f.offset) return;
    }
    schema.layout_hash = compute_schema_hash(schema);
    schemas_.insert_or_assign(schema.type_id, std::move(schema));
}

void ReflectionCatalog::unregister_type(StrId type_id) {
    entt::meta_reset(ctx_, type_id.hash);
    schemas_.erase(type_id);
}

const SchemaDesc* ReflectionCatalog::find(StrId type_id) const noexcept {
    const auto it = schemas_.find(type_id);
    return it != schemas_.end() ? &it->second : nullptr;
}

std::vector<const SchemaDesc*> ReflectionCatalog::all_schemas() const {
    std::vector<const SchemaDesc*> out;
    out.reserve(schemas_.size());
    for (const auto& [_, s] : schemas_) {
        out.push_back(&s);
    }
    return out;
}

bool ReflectionCatalog::read_field_bytes(const SchemaDesc& schema, StrId field_id, const void* instance,
                                         MutByteSpan out) noexcept {
    if (instance == nullptr) return false;
    for (const FieldDesc& f : schema.fields) {
        if (f.id == field_id) {
            if (out.size() < f.size || f.offset > schema.size || f.size > schema.size - f.offset) return false;
            std::memcpy(out.data(), static_cast<const byte*>(instance) + f.offset, f.size);
            return true;
        }
    }
    return false;
}

bool ReflectionCatalog::write_field_bytes(const SchemaDesc& schema, StrId field_id, void* instance,
                                          ByteSpan in) noexcept {
    if (instance == nullptr) return false;
    for (const FieldDesc& f : schema.fields) {
        if (f.id == field_id) {
            if (in.size() != f.size || f.offset > schema.size || f.size > schema.size - f.offset) return false;
            std::memcpy(static_cast<byte*>(instance) + f.offset, in.data(), f.size);
            return true;
        }
    }
    return false;
}

std::vector<byte> ReflectionCatalog::serialize_binary(const SchemaDesc& schema, const void* instance) {
    std::vector<byte> out(sizeof(u64) + schema.size);
    const u64 hash = schema.layout_hash != 0 ? schema.layout_hash : compute_schema_hash(schema);
    std::memcpy(out.data(), &hash, sizeof(u64));
    if (instance != nullptr && schema.size > 0) {
        std::memcpy(out.data() + sizeof(u64), instance, schema.size);
    }
    return out;
}

bool ReflectionCatalog::deserialize_binary(const SchemaDesc& schema, ByteSpan data, void* instance) noexcept {
    if (instance == nullptr || data.size() != sizeof(u64) + schema.size) return false;
    u64 stored_hash = 0;
    std::memcpy(&stored_hash, data.data(), sizeof(u64));
    const u64 expected_hash = schema.layout_hash != 0 ? schema.layout_hash : compute_schema_hash(schema);
    if (stored_hash != expected_hash) return false;
    if (schema.size > 0) {
        std::memcpy(instance, data.data() + sizeof(u64), schema.size);
    }
    return true;
}

} // namespace engine::sim
