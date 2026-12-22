#include <engine/base/hash.hpp>
#include <engine/sim/reflection.hpp>

#include <cstring>

namespace sim {

namespace {

constexpr void HashMixU64(u64& h, u64 v) noexcept {
    h = core::Fnv1a64MixU64(h, v);
}

} // namespace

u64 ComputeSchemaHash(const SchemaDesc& schema) noexcept {
    u64 h = core::kFnv1a64OffsetBasis;
    HashMixU64(h, schema.type_id.hash);
    HashMixU64(h, static_cast<u64>(schema.size));
    HashMixU64(h, static_cast<u64>(schema.align));
    for (const FieldDesc& f : schema.fields) {
        HashMixU64(h, core::HashStr64(f.name));
        HashMixU64(h, static_cast<u64>(f.offset));
        HashMixU64(h, static_cast<u64>(f.size));
        HashMixU64(h, static_cast<u64>(f.kind));
    }
    return h;
}

void ReflectionCatalog::RegisterSchema(SchemaDesc schema) {
    if (schema.type_id.empty()) schema.type_id = StrID{schema.name};
    for (FieldDesc& f : schema.fields) {
        if (f.id.empty()) f.id = StrID{f.name};
        if (f.offset > schema.size || f.size > schema.size - f.offset) return;
    }
    schema.layout_hash = ComputeSchemaHash(schema);
    m_schemas.insert_or_assign(schema.type_id, std::move(schema));
}

void ReflectionCatalog::UnregisterType(StrID type_id) {
    entt::meta_reset(m_ctx, type_id.hash);
    m_schemas.erase(type_id);
}

const SchemaDesc* ReflectionCatalog::find(StrID type_id) const noexcept {
    const auto it = m_schemas.find(type_id);
    return it != m_schemas.end() ? &it->second : nullptr;
}

std::vector<const SchemaDesc*> ReflectionCatalog::AllSchemas() const {
    std::vector<const SchemaDesc*> out;
    out.reserve(m_schemas.size());
    for (const auto& [_, s] : m_schemas) {
        out.push_back(&s);
    }
    return out;
}

bool ReflectionCatalog::ReadFieldBytes(const SchemaDesc& schema, StrID field_id, const void* instance,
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

bool ReflectionCatalog::WriteFieldBytes(const SchemaDesc& schema, StrID field_id, void* instance,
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

std::vector<byte> ReflectionCatalog::SerializeBinary(const SchemaDesc& schema, const void* instance) {
    std::vector<byte> out(sizeof(u64) + schema.size);
    const u64 hash = schema.layout_hash != 0 ? schema.layout_hash : ComputeSchemaHash(schema);
    std::memcpy(out.data(), &hash, sizeof(u64));
    if (instance != nullptr && schema.size > 0) {
        std::memcpy(out.data() + sizeof(u64), instance, schema.size);
    }
    return out;
}

bool ReflectionCatalog::DeserializeBinary(const SchemaDesc& schema, ByteSpan data, void* instance) noexcept {
    if (instance == nullptr || data.size() != sizeof(u64) + schema.size) return false;
    u64 stored_hash = 0;
    std::memcpy(&stored_hash, data.data(), sizeof(u64));
    const u64 expected_hash = schema.layout_hash != 0 ? schema.layout_hash : ComputeSchemaHash(schema);
    if (stored_hash != expected_hash) return false;
    if (schema.size > 0) {
        std::memcpy(instance, data.data() + sizeof(u64), schema.size);
    }
    return true;
}

} // namespace sim
