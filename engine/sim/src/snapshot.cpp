#include <engine/core/vfs.hpp>
#include <engine/sim/snapshot.hpp>
#include <engine/sim/world.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <entt/entity/snapshot.hpp>
#include <iomanip>
#include <mutex>
#include <sstream>

namespace engine::sim {

namespace {

inline constexpr u32 kSnapshotMagic = 0x534E4150u; // "SNAP"
inline constexpr u32 kSnapshotVersion = 1u;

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

[[nodiscard]] Str bytes_to_hex(ByteSpan bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    Str out;
    out.reserve(bytes.size() * 2);
    for (const byte b : bytes) {
        const u8 v = static_cast<u8>(b);
        out.push_back(kHex[v >> 4u]);
        out.push_back(kHex[v & 0x0Fu]);
    }
    return out;
}

[[nodiscard]] bool hex_to_bytes(StrView hex, std::vector<byte>& out) {
    if ((hex.size() % 2) != 0) return false;
    out.resize(hex.size() / 2);
    auto nibble = [](char c) -> i32 {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    for (usize i = 0; i < out.size(); ++i) {
        const i32 hi = nibble(hex[i * 2]);
        const i32 lo = nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<byte>((static_cast<u32>(hi) << 4u) | static_cast<u32>(lo));
    }
    return true;
}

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
        u64 ent_count = 0;
        ar(ent_count);
        if (!ar.ok() || ent_count > ar.remaining() / sizeof(entt::entity)) return false;
        for (u64 i = 0; i < ent_count; ++i) {
            entt::entity e = entt::null;
            std::vector<byte> raw;
            ar(e);
            if (!ar.read_bytes(raw)) return false;
            if (dyn != nullptr) {
                (void)dyn->emplace(s.type_id, e, ByteSpan{raw.data(), raw.size()});
            }
        }
    }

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

    return ar.ok();
}

Str save_world_json(const entt::registry& registry, const DynamicPodStorage* dyn, const ModSaveStore* mod_saves) {
    const WorldSnapshotBinary bin = save_world_binary(registry, dyn, mod_saves);
    const auto* ent_storage = registry.storage<entt::entity>();
    const usize ent_count = ent_storage != nullptr ? ent_storage->free_list() : 0u;
    std::ostringstream oss;
    oss << R"({"format":"open_world_snapshot","version":)" << kSnapshotVersion << ",\"entity_count\":" << ent_count
        << R"(,"saves":{"mods":{)";

    if (mod_saves != nullptr) {
        std::vector<Str> keys;
        keys.reserve(mod_saves->blobs.size());
        for (const auto& [k, _] : mod_saves->blobs) keys.push_back(k);
        std::ranges::sort(keys);
        for (usize i = 0; i < keys.size(); ++i) {
            if (i > 0) oss << ',';
            const auto& blob = mod_saves->blobs.at(keys[i]);
            oss << '"';
            for (const char c : keys[i]) {
                if (c == '"' || c == '\\') {
                    oss << '\\' << c;
                } else if (static_cast<unsigned char>(c) < 0x20u) {
                    oss << "\\u00" << std::hex << std::setfill('0') << std::setw(2)
                        << static_cast<unsigned>(static_cast<unsigned char>(c)) << std::dec;
                } else {
                    oss << c;
                }
            }
            oss << "\":\"" << bytes_to_hex(ByteSpan{blob.data(), blob.size()}) << '"';
        }
    }

    oss << R"(}},"payload_hex":")" << bytes_to_hex(ByteSpan{bin.bytes.data(), bin.bytes.size()}) << "\"}";
    return oss.str();
}

bool load_world_json(entt::registry& registry, StrView json, DynamicPodStorage* dyn, ModSaveStore* mod_saves) {
    constexpr StrView kKey = R"("payload_hex":")";
    const usize start = json.find(kKey);
    if (start == StrView::npos) return false;
    const usize hex_begin = start + kKey.size();
    const usize hex_end = json.find('"', hex_begin);
    if (hex_end == StrView::npos) return false;

    std::vector<byte> raw;
    if (!hex_to_bytes(json.substr(hex_begin, hex_end - hex_begin), raw)) {
        return false;
    }
    return load_world_binary(registry, ByteSpan{raw.data(), raw.size()}, dyn, mod_saves);
}

bool clone_world(const SimWorld& src, SimWorld& dst) {
    const WorldSnapshotBinary snap = save_world_binary(src.registry(), &src.dynamic_storage(), &src.mod_saves());
    return load_world_binary(dst.registry(), ByteSpan{snap.bytes.data(), snap.bytes.size()}, &dst.dynamic_storage(),
                             &dst.mod_saves());
}

namespace {
inline constexpr u32 kCompressedSnapshotMagic = 0x5A504E53u; // "SNPZ"
} // namespace

WorldSnapshotBinary compress_snapshot_bytes(ByteSpan raw_snapshot, i32 zstd_level) {
    WorldSnapshotBinary out{};
    if (raw_snapshot.empty()) return out;
    auto compressed = engine::vfs::zstd_compress(raw_snapshot, zstd_level);
    if (!compressed) {
        out.bytes.assign(raw_snapshot.begin(), raw_snapshot.end());
        return out;
    }
    const u32 magic = kCompressedSnapshotMagic;
    const u32 raw_size = static_cast<u32>(raw_snapshot.size());
    out.bytes.resize(8u + compressed->size());
    std::memcpy(out.bytes.data(), &magic, 4u);
    std::memcpy(out.bytes.data() + 4u, &raw_size, 4u);
    if (!compressed->empty()) {
        std::memcpy(out.bytes.data() + 8u, compressed->data(), compressed->size());
    }
    return out;
}

Opt<std::vector<byte>> decompress_snapshot_bytes(ByteSpan data) {
    if (data.size() < 8u) return std::nullopt;
    u32 magic = 0u;
    std::memcpy(&magic, data.data(), 4u);
    if (magic != kCompressedSnapshotMagic) {
        return std::vector<byte>(data.begin(), data.end());
    }
    u32 expected_size = 0u;
    std::memcpy(&expected_size, data.data() + 4u, 4u);
    auto inflated = engine::vfs::zstd_decompress(data.subspan(8u), std::max<usize>(expected_size, 1u));
    if (!inflated || inflated->size() != expected_size) return std::nullopt;
    return std::move(*inflated);
}

WorldSnapshotBinary save_world_compressed(const entt::registry& registry, const DynamicPodStorage* dyn,
                                          const ModSaveStore* mod_saves, i32 zstd_level) {
    const WorldSnapshotBinary raw = save_world_binary(registry, dyn, mod_saves);
    return compress_snapshot_bytes(ByteSpan{raw.bytes.data(), raw.bytes.size()}, zstd_level);
}

bool load_world_compressed(entt::registry& registry, ByteSpan data, DynamicPodStorage* dyn, ModSaveStore* mod_saves) {
    const auto raw = decompress_snapshot_bytes(data);
    if (!raw) return false;
    return load_world_binary(registry, ByteSpan{raw->data(), raw->size()}, dyn, mod_saves);
}

struct AsyncSnapshotSaver::Impl {
    engine::core::JobSystem& jobs;
    mutable std::mutex mtx;
    mutable std::condition_variable cv;
    u64 in_flight = 0u;
    AsyncSaveStats stats{};

    explicit Impl(engine::core::JobSystem& js) : jobs(js) {}
};

AsyncSnapshotSaver::AsyncSnapshotSaver(engine::core::JobSystem& jobs) : impl_(std::make_unique<Impl>(jobs)) {}

AsyncSnapshotSaver::~AsyncSnapshotSaver() {
    wait_all();
}

void AsyncSnapshotSaver::submit(WorldSnapshotBinary raw_snapshot, CompletionCallback on_done, bool async_enabled,
                                i32 zstd_level) {
    auto run_work = [impl = impl_.get(), raw = std::move(raw_snapshot), cb = std::move(on_done), zstd_level]() mutable {
        const auto t0 = std::chrono::steady_clock::now();
        const usize raw_sz = raw.bytes.size();
        WorldSnapshotBinary compressed =
            compress_snapshot_bytes(ByteSpan{raw.bytes.data(), raw.bytes.size()}, zstd_level);
        const usize comp_sz = compressed.bytes.size();
        const auto t1 = std::chrono::steady_clock::now();
        const u64 us = static_cast<u64>(std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());

        if (cb) cb(std::move(compressed));

        std::scoped_lock lock(impl->mtx);
        ++impl->stats.completed_saves;
        impl->stats.last_raw_bytes = raw_sz;
        impl->stats.last_compressed_bytes = comp_sz;
        impl->stats.last_compress_us = us;
    };

    if (!async_enabled) {
        run_work();
        return;
    }

    {
        std::scoped_lock lock(impl_->mtx);
        ++impl_->in_flight;
    }

    auto task_ptr = std::make_shared<decltype(run_work)>(std::move(run_work));
    Impl* impl = impl_.get();
    impl->jobs.submit_async([impl, task_ptr = std::move(task_ptr)](u32) {
        (*task_ptr)();
        std::scoped_lock lock(impl->mtx);
        --impl->in_flight;
        impl->cv.notify_all();
    });
}

void AsyncSnapshotSaver::wait_all() {
    if (!impl_) return;
    std::unique_lock lock(impl_->mtx);
    impl_->cv.wait(lock, [this] { return impl_->in_flight == 0u; });
}

u64 AsyncSnapshotSaver::pending_count() const {
    std::scoped_lock lock(impl_->mtx);
    return impl_->in_flight;
}

AsyncSaveStats AsyncSnapshotSaver::stats() const {
    std::scoped_lock lock(impl_->mtx);
    return impl_->stats;
}

} // namespace engine::sim
