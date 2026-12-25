#include <engine/core/profile.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/sim/snapshot.hpp>
#include <engine/sim/world.hpp>

#include "snapshot_format.hpp"

#include <algorithm>
#include <cstring>

namespace sim {

bool CloneWorld(const SimWorld& src, SimWorld& dst) {
    const WorldSnapshotBinary snap = SaveWorldBinary(src.Registry(), &src.DynamicStorage(), &src.ModSaves());
    return LoadWorldBinary(dst.Registry(), ByteSpan{snap.bytes.data(), snap.bytes.size()}, &dst.DynamicStorage(),
                           &dst.ModSaves());
}

namespace {

constexpr usize kSnapshotMagicBytes = 4u;
constexpr usize kSnapshotSizeOffset = 4u;
constexpr usize kSnapshotSizeBytes = 4u;
constexpr usize kSnapshotHeaderBytes = kSnapshotMagicBytes + kSnapshotSizeBytes;

} // namespace

WorldSnapshotBinary CompressSnapshotBytes(ByteSpan raw_snapshot, i32 zstd_level) {
    ENGINE_PROFILE_ZONE_NAMED("snapshot_compress");
    WorldSnapshotBinary out{};
    if (raw_snapshot.empty()) return out;
    auto compressed = io::ZstdCompress(raw_snapshot, zstd_level);
    if (!compressed) {
        out.bytes.assign(raw_snapshot.begin(), raw_snapshot.end());
        return out;
    }
    const u32 magic = kCompressedSnapshotMagic;
    const u32 raw_size = static_cast<u32>(raw_snapshot.size());
    out.bytes.resize(kSnapshotHeaderBytes + compressed->size());
    std::memcpy(out.bytes.data(), &magic, kSnapshotMagicBytes);
    std::memcpy(out.bytes.data() + kSnapshotSizeOffset, &raw_size, kSnapshotSizeBytes);
    if (!compressed->empty()) {
        std::memcpy(out.bytes.data() + kSnapshotHeaderBytes, compressed->data(), compressed->size());
    }
    return out;
}

Opt<std::vector<byte>> DecompressSnapshotBytes(ByteSpan data) {
    if (data.size() < kSnapshotHeaderBytes) return std::nullopt;
    u32 magic = 0u;
    std::memcpy(&magic, data.data(), kSnapshotMagicBytes);
    if (magic != kCompressedSnapshotMagic) {
        return std::vector<byte>(data.begin(), data.end());
    }
    u32 expected_size = 0u;
    std::memcpy(&expected_size, data.data() + kSnapshotSizeOffset, kSnapshotSizeBytes);
    auto inflated = io::ZstdDecompress(data.subspan(kSnapshotHeaderBytes), std::max<usize>(expected_size, 1u));
    if (!inflated || inflated->size() != expected_size) return std::nullopt;
    return std::move(*inflated);
}

WorldSnapshotBinary SaveWorldCompressed(const entt::registry& registry, const DynamicPodStorage* dyn,
                                        const ModSaveStore* mod_saves, i32 zstd_level) {
    const WorldSnapshotBinary raw = SaveWorldBinary(registry, dyn, mod_saves);
    return CompressSnapshotBytes(ByteSpan{raw.bytes.data(), raw.bytes.size()}, zstd_level);
}

bool LoadWorldCompressed(entt::registry& registry, ByteSpan data, DynamicPodStorage* dyn, ModSaveStore* mod_saves) {
    const auto raw = DecompressSnapshotBytes(data);
    if (!raw) return false;
    return LoadWorldBinary(registry, ByteSpan{raw->data(), raw->size()}, dyn, mod_saves);
}

} // namespace sim
