#pragma once

// World snapshot serialization (binary & JSON via entt::snapshot / entt::snapshot_loader + SchemaDesc),
// full world cloning (for saves & PIE), and namespaced mod save blob storage (saves.mods[mod_id]).

#include <engine/core/jobs/jobs.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/components.hpp>
#include <engine/sim/mod_profile.hpp>
#include <engine/sim/reflection.hpp>

#include <entt/entity/registry.hpp>
#include <functional>
#include <memory>
#include <vector>

namespace sim {

using core::byte;
using core::ByteSpan;
using core::i32;
using core::JobSystem;
using core::Opt;
using core::Str;
using core::StrView;
using core::u64;
using core::usize;

class SimWorld;

struct WorldSnapshotBinary {
    std::vector<byte> bytes;
};

[[nodiscard]] WorldSnapshotBinary SaveWorldBinary(const entt::registry& registry,
                                                  const DynamicPodStorage* dyn = nullptr,
                                                  const ModSaveStore* mod_saves = nullptr);

[[nodiscard]] bool LoadWorldBinary(entt::registry& registry, ByteSpan data, DynamicPodStorage* dyn = nullptr,
                                   ModSaveStore* mod_saves = nullptr);

[[nodiscard]] Str SaveWorldJson(const entt::registry& registry, const DynamicPodStorage* dyn = nullptr,
                                const ModSaveStore* mod_saves = nullptr);

[[nodiscard]] bool LoadWorldJson(entt::registry& registry, StrView json, DynamicPodStorage* dyn = nullptr,
                                 ModSaveStore* mod_saves = nullptr);

[[nodiscard]] bool CloneWorld(const SimWorld& src, SimWorld& dst);

inline constexpr i32 kDefaultSnapshotZstdLevel = 3;

// Zstd-compressed binary snapshot ("SNPZ" envelope; load_world_compressed transparently
// accepts both compressed "SNPZ" and legacy uncompressed "SNAP" payloads).
[[nodiscard]] WorldSnapshotBinary SaveWorldCompressed(const entt::registry& registry,
                                                      const DynamicPodStorage* dyn = nullptr,
                                                      const ModSaveStore* mod_saves = nullptr,
                                                      i32 zstd_level = kDefaultSnapshotZstdLevel);

[[nodiscard]] bool LoadWorldCompressed(entt::registry& registry, ByteSpan data, DynamicPodStorage* dyn = nullptr,
                                       ModSaveStore* mod_saves = nullptr);

// Compresses a raw binary snapshot payload into a "SNPZ" envelope (or decompresses it).
[[nodiscard]] WorldSnapshotBinary CompressSnapshotBytes(ByteSpan raw_snapshot,
                                                        i32 zstd_level = kDefaultSnapshotZstdLevel);
[[nodiscard]] Opt<std::vector<byte>> DecompressSnapshotBytes(ByteSpan data);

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

    explicit AsyncSnapshotSaver(core::JobSystem& jobs);
    ~AsyncSnapshotSaver();

    AsyncSnapshotSaver(const AsyncSnapshotSaver&) = delete;
    AsyncSnapshotSaver& operator=(const AsyncSnapshotSaver&) = delete;

    void Submit(WorldSnapshotBinary raw_snapshot, CompletionCallback on_done, bool async_enabled = true,
                i32 zstd_level = kDefaultSnapshotZstdLevel);
    void WaitAll();
    [[nodiscard]] u64 PendingCount() const;
    [[nodiscard]] AsyncSaveStats Stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace sim
