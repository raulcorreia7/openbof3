#pragma once

// World snapshot serialization (binary & JSON via entt::snapshot / entt::snapshot_loader + SchemaDesc),
// full world cloning (for saves & PIE), and namespaced mod save blob storage (saves.mods[mod_id]).

#include <engine/core/jobs.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/components.hpp>
#include <engine/sim/reflection.hpp>

#include <ankerl/unordered_dense.h>
#include <entt/entity/registry.hpp>
#include <functional>
#include <memory>
#include <vector>

namespace engine::sim {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

class SimWorld;

// Namespaced mod save blob store (saves.mods[mod_id]).
struct ModSaveStore {
    ankerl::unordered_dense::map<Str, std::vector<byte>> blobs;

    void set(StrView mod_id, ByteSpan data) { blobs[Str(mod_id)].assign(data.begin(), data.end()); }

    [[nodiscard]] Opt<ByteSpan> get(StrView mod_id) const noexcept {
        const auto it = blobs.find(Str(mod_id));
        if (it == blobs.end()) return std::nullopt;
        return ByteSpan{it->second.data(), it->second.size()};
    }

    void clear() { blobs.clear(); }
};

struct WorldSnapshotBinary {
    std::vector<byte> bytes;
};

[[nodiscard]] WorldSnapshotBinary save_world_binary(const entt::registry& registry,
                                                    const DynamicPodStorage* dyn = nullptr,
                                                    const ModSaveStore* mod_saves = nullptr);

[[nodiscard]] bool load_world_binary(entt::registry& registry, ByteSpan data, DynamicPodStorage* dyn = nullptr,
                                     ModSaveStore* mod_saves = nullptr);

[[nodiscard]] Str save_world_json(const entt::registry& registry, const DynamicPodStorage* dyn = nullptr,
                                  const ModSaveStore* mod_saves = nullptr);

[[nodiscard]] bool load_world_json(entt::registry& registry, StrView json, DynamicPodStorage* dyn = nullptr,
                                   ModSaveStore* mod_saves = nullptr);

[[nodiscard]] bool clone_world(const SimWorld& src, SimWorld& dst);

// Zstd-compressed binary snapshot ("SNPZ" envelope; load_world_compressed transparently
// accepts both compressed "SNPZ" and legacy uncompressed "SNAP" payloads).
[[nodiscard]] WorldSnapshotBinary save_world_compressed(const entt::registry& registry,
                                                        const DynamicPodStorage* dyn = nullptr,
                                                        const ModSaveStore* mod_saves = nullptr, i32 zstd_level = 3);

[[nodiscard]] bool load_world_compressed(entt::registry& registry, ByteSpan data, DynamicPodStorage* dyn = nullptr,
                                         ModSaveStore* mod_saves = nullptr);

// Compresses a raw binary snapshot payload into a "SNPZ" envelope (or decompresses it).
[[nodiscard]] WorldSnapshotBinary compress_snapshot_bytes(ByteSpan raw_snapshot, i32 zstd_level = 3);
[[nodiscard]] Opt<std::vector<byte>> decompress_snapshot_bytes(ByteSpan data);

struct AsyncSaveStats {
    u64 completed_saves = 0u;
    usize last_raw_bytes = 0u;
    usize last_compressed_bytes = 0u;
    u64 last_compress_us = 0u;
};

// Offloads Zstd snapshot compression and write callbacks to JobSystem worker threads.
// When `async_enabled` is false (e.g. deterministic test/vanilla mode), executes synchronously.
class AsyncSnapshotSaver {
public:
    using CompletionCallback = std::function<void(WorldSnapshotBinary compressed)>;

    explicit AsyncSnapshotSaver(engine::core::JobSystem& jobs);
    ~AsyncSnapshotSaver();

    AsyncSnapshotSaver(const AsyncSnapshotSaver&) = delete;
    AsyncSnapshotSaver& operator=(const AsyncSnapshotSaver&) = delete;

    void submit(WorldSnapshotBinary raw_snapshot, CompletionCallback on_done, bool async_enabled = true,
                i32 zstd_level = 3);
    void wait_all();
    [[nodiscard]] u64 pending_count() const;
    [[nodiscard]] AsyncSaveStats stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace engine::sim
