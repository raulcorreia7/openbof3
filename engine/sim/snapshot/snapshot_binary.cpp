#include <engine/sim/snapshot.hpp>
#include <engine/sim/world.hpp>

#include "snapshot_format.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <exception>

namespace sim {

namespace {

// Version 1 reserves sizeof(T) per record. Keep the offsets of old saves,
// but leave alignment padding zero when constructing a fresh component.
template <typename T> constexpr usize kPayloadBytes = sizeof(T);

template <> constexpr usize kPayloadBytes<Parent> = offsetof(Parent, depth) + sizeof(Parent::depth);
template <> constexpr usize kPayloadBytes<Children> = offsetof(Children, count) + sizeof(Children::count);

class BinaryOutArchive {
public:
    std::vector<byte> buf;

    template <class T>
        requires std::is_trivially_copyable_v<T>
    void operator()(const T& value) {
        const usize old = buf.size();
        buf.resize(old + sizeof(T));
        std::memcpy(buf.data() + old, &value, kPayloadBytes<T>);
    }

    void WriteBytes(ByteSpan data) {
        const u64 len = static_cast<u64>(data.size());
        (*this)(len);
        if (!data.empty()) {
            const usize old = buf.size();
            buf.resize(old + data.size());
            std::memcpy(buf.data() + old, data.data(), data.size());
        }
    }

    void WriteString(StrView s) { WriteBytes(ByteSpan{reinterpret_cast<const byte*>(s.data()), s.size()}); }
};

class BinaryInArchive {
public:
    explicit BinaryInArchive(ByteSpan data) noexcept : m_data(data) {}

    template <class T>
        requires std::is_trivially_copyable_v<T>
    void operator()(T& value) {
        if (!m_ok || sizeof(T) > m_data.size() - m_pos) {
            m_ok = false;
            return;
        }
        std::memcpy(&value, m_data.data() + m_pos, sizeof(T));
        m_pos += sizeof(T);
    }

    [[nodiscard]] usize Remaining() const noexcept { return m_data.size() - m_pos; }

    [[nodiscard]] bool ReadBytes(std::vector<byte>& out) {
        u64 len = 0;
        (*this)(len);
        if (!m_ok || len > m_data.size() - m_pos) {
            m_ok = false;
            return false;
        }
        out.resize(static_cast<usize>(len));
        if (len > 0) {
            std::memcpy(out.data(), m_data.data() + m_pos, static_cast<usize>(len));
            m_pos += static_cast<usize>(len);
        }
        return true;
    }

    [[nodiscard]] bool ReadString(Str& out) {
        std::vector<byte> raw;
        if (!ReadBytes(raw)) return false;
        out.resize(raw.size());
        if (!raw.empty()) std::memcpy(out.data(), raw.data(), raw.size());
        return true;
    }

    [[nodiscard]] bool Ok() const noexcept { return m_ok; }

private:
    ByteSpan m_data;
    usize m_pos = 0;
    bool m_ok = true;
};

void WriteSchema(BinaryOutArchive& ar, const SchemaDesc& s) {
    ar(s.type_id.hash);
    ar.WriteString(s.name);
    ar(static_cast<u64>(s.size));
    ar(static_cast<u64>(s.align));
    ar(s.layout_hash);
    ar(static_cast<u64>(s.fields.size()));
    for (const FieldDesc& f : s.fields) {
        ar.WriteString(f.name);
        ar(f.id.hash);
        ar(static_cast<u64>(f.offset));
        ar(static_cast<u64>(f.size));
        ar(static_cast<u8>(f.kind));
    }
}

[[nodiscard]] bool ReadSchema(BinaryInArchive& ar, SchemaDesc& s) {
    u64 type_hash = 0;
    u64 size = 0;
    u64 align = 0;
    u64 field_count = 0;
    ar(type_hash);
    if (!ar.ReadString(s.name)) return false;
    ar(size);
    ar(align);
    ar(s.layout_hash);
    ar(field_count);
    if (!ar.Ok()) return false;

    s.type_id = StrID{type_hash};
    s.size = static_cast<usize>(size);
    s.align = static_cast<usize>(align);
    constexpr usize kMinSerializedFieldBytes = 25u;
    if (field_count > ar.Remaining() / kMinSerializedFieldBytes) return false;
    s.fields.clear();
    s.fields.reserve(static_cast<usize>(field_count));
    for (u64 i = 0; i < field_count; ++i) {
        FieldDesc f{};
        u64 fid = 0;
        u64 foff = 0;
        u64 fsize = 0;
        u8 fkind = 0;
        if (!ar.ReadString(f.name)) return false;
        ar(fid);
        ar(foff);
        ar(fsize);
        ar(fkind);
        if (!ar.Ok()) return false;
        f.id = StrID{fid};
        f.offset = static_cast<usize>(foff);
        f.size = static_cast<usize>(fsize);
        f.kind = static_cast<FieldKind>(fkind);
        s.fields.push_back(std::move(f));
    }
    return true;
}

[[nodiscard]] bool LoadPoolEntities(BinaryInArchive& ar, DynamicPodStorage* dyn, StrID type_id) {
    u64 ent_count = 0;
    ar(ent_count);
    if (!ar.Ok() || ent_count > ar.Remaining() / sizeof(u64)) return false;
    for (u64 i = 0; i < ent_count; ++i) {
        u64 raw_e = 0u;
        std::vector<byte> raw;
        ar(raw_e);
        if (!ar.ReadBytes(raw)) return false;
        if (dyn != nullptr) {
            (void)dyn->emplace(type_id, EntityFromRaw(raw_e), ByteSpan{raw.data(), raw.size()});
        }
    }
    return true;
}

template <class T> void WriteComponentPool(BinaryOutArchive& ar, const EntityStore& registry) {
    const auto* pool = registry.storage<T>();
    if (pool == nullptr) {
        ar(u64{0u});
        return;
    }
    const auto& ents = pool->Entities();
    ar(static_cast<u64>(ents.size()));
    for (const Entity e : ents) {
        ar(EntityToRaw(e));
        if constexpr (!std::is_empty_v<T>) {
            ar(pool->get(e));
        }
    }
}

template <class T> [[nodiscard]] bool ReadComponentPool(BinaryInArchive& ar, EntityStore& registry) {
    u64 count = 0u;
    ar(count);
    constexpr usize kMinEntryBytes = sizeof(u64) + (std::is_empty_v<T> ? 0u : sizeof(T));
    if (!ar.Ok() || count > ar.Remaining() / kMinEntryBytes) return false;
    for (u64 i = 0u; i < count; ++i) {
        u64 raw_e = 0u;
        ar(raw_e);
        const Entity e = EntityFromRaw(raw_e);
        if (!ar.Ok() || !registry.valid(e)) return false;
        if constexpr (std::is_empty_v<T>) {
            registry.emplace<T>(e);
        } else {
            T val{};
            ar(val);
            if (!ar.Ok()) return false;
            registry.emplace<T>(e, val);
        }
    }
    return ar.Ok();
}

[[nodiscard]] bool LoadDynamicPools(BinaryInArchive& ar, DynamicPodStorage* dyn) {
    u64 pool_count = 0;
    ar(pool_count);
    constexpr usize kMinSerializedPoolBytes = 32u;
    if (!ar.Ok() || pool_count > ar.Remaining() / kMinSerializedPoolBytes) return false;

    if (dyn != nullptr) dyn->clear();
    for (u64 p = 0; p < pool_count; ++p) {
        SchemaDesc s{};
        if (!ReadSchema(ar, s)) return false;
        if (dyn != nullptr) {
            (void)dyn->RegisterComponent(s);
        }
        if (!LoadPoolEntities(ar, dyn, s.type_id)) return false;
    }
    return true;
}

[[nodiscard]] bool LoadModSaves(BinaryInArchive& ar, ModSaveStore* mod_saves) {
    u64 mod_count = 0;
    ar(mod_count);
    constexpr usize kMinSerializedModSaveBytes = 16u;
    if (!ar.Ok() || mod_count > ar.Remaining() / kMinSerializedModSaveBytes) return false;

    if (mod_saves != nullptr) mod_saves->clear();
    for (u64 m = 0; m < mod_count; ++m) {
        Str mod_id;
        std::vector<byte> blob;
        if (!ar.ReadString(mod_id) || !ar.ReadBytes(blob)) return false;
        if (mod_saves != nullptr) {
            mod_saves->Set(mod_id, ByteSpan{blob.data(), blob.size()});
        }
    }
    return true;
}

} // namespace

WorldSnapshotBinary SaveWorldBinary(const EntityStore& registry, const DynamicPodStorage* dyn,
                                    const ModSaveStore* mod_saves) {
    BinaryOutArchive ar{};
    ar(kSnapshotMagic);
    ar(kSnapshotVersion);

    const auto entities = registry.Entities();
    ar(static_cast<u64>(entities.size()));
    for (const Entity e : entities) {
        ar(EntityToRaw(e));
    }
    WriteComponentPool<Transform>(ar, registry);
    WriteComponentPool<PrevTransform>(ar, registry);
    WriteComponentPool<WorldTransform>(ar, registry);
    WriteComponentPool<Teleported>(ar, registry);
    WriteComponentPool<Name>(ar, registry);
    WriteComponentPool<Parent>(ar, registry);
    WriteComponentPool<Children>(ar, registry);
    WriteComponentPool<PrefabRef>(ar, registry);

    // DynamicPodStorage pools
    if (dyn != nullptr) {
        auto comp_ids = dyn->ComponentIds();
        std::ranges::sort(comp_ids);
        ar(static_cast<u64>(comp_ids.size()));
        for (const StrID cid : comp_ids) {
            const SchemaDesc* s = dyn->FindSchema(cid);
            WriteSchema(ar, *s);
            const auto ents = dyn->Entities(cid);
            ar(static_cast<u64>(ents.size()));
            for (const Entity e : ents) {
                ar(EntityToRaw(e));
                const void* ptr = dyn->get(cid, e);
                ar.WriteBytes(ByteSpan{static_cast<const byte*>(ptr), s->size});
            }
        }
    } else {
        ar(u64{0});
    }

    // saves.mods[mod_id]
    if (mod_saves != nullptr) {
        std::vector<Str> keys;
        keys.reserve(mod_saves->blobs.size());
        for (const auto& [k, _] : mod_saves->blobs) keys.push_back(k);
        std::ranges::sort(keys);
        ar(static_cast<u64>(keys.size()));
        for (const Str& k : keys) {
            ar.WriteString(k);
            const auto& blob = mod_saves->blobs.at(k);
            ar.WriteBytes(ByteSpan{blob.data(), blob.size()});
        }
    } else {
        ar(u64{0});
    }

    return WorldSnapshotBinary{std::move(ar.buf)};
}

bool LoadWorldBinary(EntityStore& registry, ByteSpan data, DynamicPodStorage* dyn, ModSaveStore* mod_saves) {
    BinaryInArchive ar{data};
    u32 magic = 0;
    u32 version = 0;
    ar(magic);
    ar(version);
    if (!ar.Ok() || magic != kSnapshotMagic || version != kSnapshotVersion) {
        return false;
    }

    registry.clear();
    u64 ent_count = 0u;
    ar(ent_count);
    if (!ar.Ok() || ent_count > ar.Remaining() / sizeof(u64)) {
        registry.clear();
        return false;
    }
    for (u64 i = 0u; i < ent_count; ++i) {
        u64 raw_e = 0u;
        ar(raw_e);
        if (!ar.Ok()) {
            registry.clear();
            return false;
        }
        (void)registry.create(EntityFromRaw(raw_e));
    }

    const bool pools_ok =
        ReadComponentPool<Transform>(ar, registry) && ReadComponentPool<PrevTransform>(ar, registry) &&
        ReadComponentPool<WorldTransform>(ar, registry) && ReadComponentPool<Teleported>(ar, registry) &&
        ReadComponentPool<Name>(ar, registry) && ReadComponentPool<Parent>(ar, registry) &&
        ReadComponentPool<Children>(ar, registry) && ReadComponentPool<PrefabRef>(ar, registry);
    if (!pools_ok) {
        registry.clear();
        return false;
    }

    if (!ar.Ok()) return false;
    if (!LoadDynamicPools(ar, dyn)) return false;
    if (!LoadModSaves(ar, mod_saves)) return false;
    return ar.Ok();
}

} // namespace sim
