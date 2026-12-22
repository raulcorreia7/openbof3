#include <engine/sim/snapshot.hpp>
#include <engine/sim/world.hpp>

#include "snapshot_format.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <entt/entity/snapshot.hpp>
#include <exception>

namespace engine::sim {

namespace {

// Version 1 reserves sizeof(T) per record. Keep the offsets of old saves,
// but leave alignment padding zero when EnTT constructs a fresh component.
template <typename T> constexpr usize payload_bytes = sizeof(T);

template <> constexpr usize payload_bytes<Parent> = offsetof(Parent, depth) + sizeof(Parent::depth);
template <> constexpr usize payload_bytes<Children> = offsetof(Children, count) + sizeof(Children::count);

class BinaryOutArchive {
public:
    std::vector<byte> buf;

    template <class T>
        requires std::is_trivially_copyable_v<T>
    void operator()(const T& value) {
        const usize old = buf.size();
        buf.resize(old + sizeof(T));
        std::memcpy(buf.data() + old, &value, payload_bytes<T>);
    }

    void write_bytes(ByteSpan data) {
        const u64 len = static_cast<u64>(data.size());
        (*this)(len);
        if (!data.empty()) {
            const usize old = buf.size();
            buf.resize(old + data.size());
            std::memcpy(buf.data() + old, data.data(), data.size());
        }
    }

    void write_string(StrView s) { write_bytes(ByteSpan{reinterpret_cast<const byte*>(s.data()), s.size()}); }
};

class BinaryInArchive {
public:
    explicit BinaryInArchive(ByteSpan data) noexcept : data_(data) {}

    template <class T>
        requires std::is_trivially_copyable_v<T>
    void operator()(T& value) {
        if (!ok_ || sizeof(T) > data_.size() - pos_) {
            ok_ = false;
            return;
        }
        std::memcpy(&value, data_.data() + pos_, sizeof(T));
        pos_ += sizeof(T);
    }

    [[nodiscard]] usize remaining() const noexcept { return data_.size() - pos_; }

    [[nodiscard]] bool read_bytes(std::vector<byte>& out) {
        u64 len = 0;
        (*this)(len);
        if (!ok_ || len > data_.size() - pos_) {
            ok_ = false;
            return false;
        }
        out.resize(static_cast<usize>(len));
        if (len > 0) {
            std::memcpy(out.data(), data_.data() + pos_, static_cast<usize>(len));
            pos_ += static_cast<usize>(len);
        }
        return true;
    }

    [[nodiscard]] bool read_string(Str& out) {
        std::vector<byte> raw;
        if (!read_bytes(raw)) return false;
        out.resize(raw.size());
        if (!raw.empty()) std::memcpy(out.data(), raw.data(), raw.size());
        return true;
    }

    [[nodiscard]] bool ok() const noexcept { return ok_; }

private:
    ByteSpan data_;
    usize pos_ = 0;
    bool ok_ = true;
};

void write_schema(BinaryOutArchive& ar, const SchemaDesc& s) {
    ar(s.type_id.hash);
    ar.write_string(s.name);
    ar(static_cast<u64>(s.size));
    ar(static_cast<u64>(s.align));
    ar(s.layout_hash);
    ar(static_cast<u64>(s.fields.size()));
    for (const FieldDesc& f : s.fields) {
        ar.write_string(f.name);
        ar(f.id.hash);
        ar(static_cast<u64>(f.offset));
        ar(static_cast<u64>(f.size));
        ar(static_cast<u8>(f.kind));
    }
}

[[nodiscard]] bool read_schema(BinaryInArchive& ar, SchemaDesc& s) {
    u64 type_hash = 0;
    u64 size = 0;
    u64 align = 0;
    u64 field_count = 0;
    ar(type_hash);
    if (!ar.read_string(s.name)) return false;
    ar(size);
    ar(align);
    ar(s.layout_hash);
    ar(field_count);
    if (!ar.ok()) return false;

    s.type_id = StrId{type_hash};
    s.size = static_cast<usize>(size);
    s.align = static_cast<usize>(align);
    if (field_count > ar.remaining() / 25u) return false;
    s.fields.clear();
    s.fields.reserve(static_cast<usize>(field_count));
    for (u64 i = 0; i < field_count; ++i) {
        FieldDesc f{};
        u64 fid = 0;
        u64 foff = 0;
        u64 fsize = 0;
        u8 fkind = 0;
        if (!ar.read_string(f.name)) return false;
        ar(fid);
        ar(foff);
        ar(fsize);
        ar(fkind);
        if (!ar.ok()) return false;
        f.id = StrId{fid};
        f.offset = static_cast<usize>(foff);
        f.size = static_cast<usize>(fsize);
        f.kind = static_cast<FieldKind>(fkind);
        s.fields.push_back(std::move(f));
    }
    return true;
}

[[nodiscard]] bool load_pool_entities(BinaryInArchive& ar, DynamicPodStorage* dyn, StrId type_id) {
    u64 ent_count = 0;
    ar(ent_count);
    if (!ar.ok() || ent_count > ar.remaining() / sizeof(entt::entity)) return false;
    for (u64 i = 0; i < ent_count; ++i) {
        entt::entity e = entt::null;
        std::vector<byte> raw;
        ar(e);
        if (!ar.read_bytes(raw)) return false;
        if (dyn != nullptr) {
            (void)dyn->emplace(type_id, e, ByteSpan{raw.data(), raw.size()});
        }
    }
    return true;
}

[[nodiscard]] bool load_dynamic_pools(BinaryInArchive& ar, DynamicPodStorage* dyn) {
    u64 pool_count = 0;
    ar(pool_count);
    if (!ar.ok() || pool_count > ar.remaining() / 32u) return false;

    if (dyn != nullptr) dyn->clear();
    for (u64 p = 0; p < pool_count; ++p) {
        SchemaDesc s{};
        if (!read_schema(ar, s)) return false;
        if (dyn != nullptr) {
            (void)dyn->register_component(s);
        }
        if (!load_pool_entities(ar, dyn, s.type_id)) return false;
    }
    return true;
}

[[nodiscard]] bool load_mod_saves(BinaryInArchive& ar, ModSaveStore* mod_saves) {
    u64 mod_count = 0;
    ar(mod_count);
    if (!ar.ok() || mod_count > ar.remaining() / 16u) return false;

    if (mod_saves != nullptr) mod_saves->clear();
    for (u64 m = 0; m < mod_count; ++m) {
        Str mod_id;
        std::vector<byte> blob;
        if (!ar.read_string(mod_id) || !ar.read_bytes(blob)) return false;
        if (mod_saves != nullptr) {
            mod_saves->set(mod_id, ByteSpan{blob.data(), blob.size()});
        }
    }
    return true;
}

} // namespace

WorldSnapshotBinary save_world_binary(const entt::registry& registry, const DynamicPodStorage* dyn,
                                      const ModSaveStore* mod_saves) {
    BinaryOutArchive ar{};
    ar(kSnapshotMagic);
    ar(kSnapshotVersion);

    entt::snapshot{registry}
        .get<entt::entity>(ar)
        .get<Transform>(ar)
        .get<PrevTransform>(ar)
        .get<WorldTransform>(ar)
        .get<Teleported>(ar)
        .get<Name>(ar)
        .get<Parent>(ar)
        .get<Children>(ar)
        .get<PrefabRef>(ar);

    // DynamicPodStorage pools
    if (dyn != nullptr) {
        auto comp_ids = dyn->component_ids();
        std::ranges::sort(comp_ids);
        ar(static_cast<u64>(comp_ids.size()));
        for (const StrId cid : comp_ids) {
            const SchemaDesc* s = dyn->schema(cid);
            write_schema(ar, *s);
            const auto ents = dyn->entities(cid);
            ar(static_cast<u64>(ents.size()));
            for (const entt::entity e : ents) {
                ar(e);
                const void* ptr = dyn->get(cid, e);
                ar.write_bytes(ByteSpan{static_cast<const byte*>(ptr), s->size});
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
            ar.write_string(k);
            const auto& blob = mod_saves->blobs.at(k);
            ar.write_bytes(ByteSpan{blob.data(), blob.size()});
        }
    } else {
        ar(u64{0});
    }

    return WorldSnapshotBinary{std::move(ar.buf)};
}

bool load_world_binary(entt::registry& registry, ByteSpan data, DynamicPodStorage* dyn, ModSaveStore* mod_saves) {
    BinaryInArchive ar{data};
    u32 magic = 0;
    u32 version = 0;
    ar(magic);
    ar(version);
    if (!ar.ok() || magic != kSnapshotMagic || version != kSnapshotVersion) {
        return false;
    }

    registry.clear();
    try {
        entt::snapshot_loader{registry}
            .get<entt::entity>(ar)
            .get<Transform>(ar)
            .get<PrevTransform>(ar)
            .get<WorldTransform>(ar)
            .get<Teleported>(ar)
            .get<Name>(ar)
            .get<Parent>(ar)
            .get<Children>(ar)
            .get<PrefabRef>(ar);
    } catch (const std::exception&) {
        registry.clear();
        return false;
    }

    if (!ar.ok()) return false;
    if (!load_dynamic_pools(ar, dyn)) return false;
    if (!load_mod_saves(ar, mod_saves)) return false;
    return ar.ok();
}

} // namespace engine::sim
