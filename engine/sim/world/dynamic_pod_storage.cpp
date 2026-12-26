#include <engine/sim/reflection.hpp>

#include "schema_copy.hpp"

#include <cstring>

namespace sim {

SchemaCopy::SchemaCopy(const SchemaDesc& from, const SchemaDesc& to) {
    ankerl::unordered_dense::map<StrView, const FieldDesc*> names;
    names.reserve(from.fields.size());
    m_fields.reserve(to.fields.size());
    for (const auto& field : from.fields) names.try_emplace(field.name, &field);
    for (const auto& field : to.fields) {
        const auto it = names.find(field.name);
        if (it == names.end()) continue;
        const auto& original = *it->second;
        if (original.kind == field.kind && original.size == field.size && original.offset <= from.size &&
            original.size <= from.size - original.offset && field.offset <= to.size &&
            field.size <= to.size - field.offset)
            m_fields.push_back({original.offset, field.offset, field.size});
    }
}

void SchemaCopy::Copy(const byte* source, byte* cleared) const noexcept {
    for (const auto& field : m_fields) std::memcpy(cleared + field.to, source + field.from, field.size);
}

bool DynamicPodStorage::Layout::Prepare() {
    if (schema.type_id.empty()) schema.type_id = StrID{schema.name};
    if (schema.type_id.empty() || !schema.size) return false;
    // Small components need only a contiguous scan. Larger schemas pay for one index at registration.
    constexpr usize kLinearScanFieldThreshold = 8u;
    const bool index = schema.fields.size() > kLinearScanFieldThreshold;
    if (index) m_by_name.reserve(schema.fields.size());
    for (usize i = 0; i < schema.fields.size(); ++i) {
        auto& field = schema.fields[i];
        if (field.id.empty()) field.id = StrID{field.name};
        if (field.offset > schema.size || field.size > schema.size - field.offset) return false;
        if (index) m_by_name.try_emplace(StrID{field.name}, i);
    }
    schema.layout_hash = ComputeSchemaHash(schema);
    return true;
}

bool DynamicPodStorage::RegisterComponent(SchemaDesc schema) {
    Layout layout;
    layout.schema = std::move(schema);
    if (!layout.Prepare()) return false;
    auto [it, inserted] = m_pools.try_emplace(layout.schema.type_id);
    if (inserted) it->second.layout = std::move(layout);
    return inserted;
}

const DynamicPodStorage::Layout* DynamicPodStorage::FindLayout(StrID type_id) const noexcept {
    const auto it = m_pools.find(type_id);
    return it != m_pools.end() ? &it->second.layout : nullptr;
}

const SchemaDesc* DynamicPodStorage::FindSchema(StrID type_id) const noexcept {
    const auto* found = FindLayout(type_id);
    return found ? &found->schema : nullptr;
}

std::vector<StrID> DynamicPodStorage::ComponentIds() const {
    std::vector<StrID> out;
    out.reserve(m_pools.size());
    for (const auto& [id, _] : m_pools) out.push_back(id);
    return out;
}

void* DynamicPodStorage::emplace(StrID type_id, Entity entity, ByteSpan initial_bytes) {
    const auto it = m_pools.find(type_id);
    if (it == m_pools.end()) return nullptr;
    Pool& pool = it->second;
    const usize elem_size = pool.layout.schema.size;
    if (!initial_bytes.empty() && initial_bytes.size() != elem_size) return nullptr;

    usize dense_idx = 0;
    if (const auto sp = pool.sparse.find(entity); sp != pool.sparse.end()) {
        dense_idx = sp->second;
    } else {
        dense_idx = pool.entities.size();
        pool.dense_bytes.resize((dense_idx + 1) * elem_size, byte{0});
        pool.entities.push_back(entity);
        pool.sparse.emplace(entity, dense_idx);
        ++m_attached_counts[entity];
    }

    byte* dst = pool.dense_bytes.data() + dense_idx * elem_size;
    if (!initial_bytes.empty()) {
        std::memcpy(dst, initial_bytes.data(), elem_size);
    } else {
        std::memset(dst, 0, elem_size);
    }
    return dst;
}

void* DynamicPodStorage::get(StrID type_id, Entity entity) noexcept {
    const auto it = m_pools.find(type_id);
    if (it == m_pools.end()) return nullptr;
    Pool& pool = it->second;
    const auto sp = pool.sparse.find(entity);
    if (sp == pool.sparse.end()) return nullptr;
    return pool.dense_bytes.data() + sp->second * pool.layout.schema.size;
}

const void* DynamicPodStorage::get(StrID type_id, Entity entity) const noexcept {
    const auto it = m_pools.find(type_id);
    if (it == m_pools.end()) return nullptr;
    const Pool& pool = it->second;
    const auto sp = pool.sparse.find(entity);
    if (sp == pool.sparse.end()) return nullptr;
    return pool.dense_bytes.data() + sp->second * pool.layout.schema.size;
}

bool DynamicPodStorage::Has(StrID type_id, Entity entity) const noexcept {
    const auto it = m_pools.find(type_id);
    return it != m_pools.end() && it->second.sparse.contains(entity);
}

bool DynamicPodStorage::RemoveFromPool(Pool& pool, Entity entity) noexcept {
    const auto sp = pool.sparse.find(entity);
    if (sp == pool.sparse.end()) return false;

    const usize idx = sp->second;
    const usize last = pool.entities.size() - 1;
    const usize elem_size = pool.layout.schema.size;

    if (idx != last) {
        std::memcpy(pool.dense_bytes.data() + idx * elem_size, pool.dense_bytes.data() + last * elem_size, elem_size);
        const Entity moved = pool.entities[last];
        pool.entities[idx] = moved;
        pool.sparse[moved] = idx;
    }

    pool.dense_bytes.resize(last * elem_size);
    pool.entities.pop_back();
    pool.sparse.erase(entity);
    return true;
}

bool DynamicPodStorage::Remove(StrID type_id, Entity entity) noexcept {
    try {
        const auto it = m_pools.find(type_id);
        if (it == m_pools.end()) return false;
        if (!RemoveFromPool(it->second, entity)) return false;
        if (const auto cnt = m_attached_counts.find(entity); cnt != m_attached_counts.end()) {
            if (--cnt->second == 0u) m_attached_counts.erase(cnt);
        }
        return true;
    } catch (...) {
        return false;
    }
}

void DynamicPodStorage::OnEntityDestroyed(Entity entity) noexcept {
    try {
        if (m_attached_counts.empty()) return;
        const auto it = m_attached_counts.find(entity);
        if (it == m_attached_counts.end()) return;
        usize remaining = it->second;
        m_attached_counts.erase(it);
        for (auto& [_, pool] : m_pools) {
            if (!RemoveFromPool(pool, entity)) continue;
            if (--remaining == 0u) break;
        }
    } catch (...) {
        return;
    }
}

bool DynamicPodStorage::MigrateSchema(StrID type_id, SchemaDesc new_schema) {
    const auto it = m_pools.find(type_id);
    if (it == m_pools.end() || new_schema.size == 0) return false;
    Pool& pool = it->second;

    const auto& original = pool.layout.schema;
    new_schema.type_id = type_id;
    if (new_schema.name.empty()) new_schema.name = original.name;
    Layout next;
    next.schema = std::move(new_schema);
    if (!next.Prepare()) return false;

    const usize count = pool.entities.size();
    if (count > pool.dense_bytes.max_size() / next.schema.size) return false;
    const SchemaCopy transfer{original, next.schema};
    std::vector<byte> migrated(count * next.schema.size, byte{});
    for (usize i = 0; i < count; ++i) {
        transfer.Copy(pool.dense_bytes.data() + i * original.size, migrated.data() + i * next.schema.size);
    }
    pool.dense_bytes = std::move(migrated);
    pool.layout = std::move(next);
    return true;
}

usize DynamicPodStorage::Count(StrID type_id) const noexcept {
    const auto it = m_pools.find(type_id);
    return it != m_pools.end() ? it->second.entities.size() : 0;
}

std::vector<Entity> DynamicPodStorage::Entities(StrID type_id) const {
    const auto it = m_pools.find(type_id);
    if (it == m_pools.end()) return {};
    return it->second.entities;
}

void DynamicPodStorage::clear() {
    m_pools.clear();
    m_attached_counts.clear();
}

} // namespace sim
