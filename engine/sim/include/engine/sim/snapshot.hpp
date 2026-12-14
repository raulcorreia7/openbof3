#pragma once

// World snapshot serialization (binary & JSON via entt::snapshot / entt::snapshot_loader + SchemaDesc),
// full world cloning (for saves & PIE), and namespaced mod save blob storage (saves.mods[mod_id]).

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/components.hpp>
#include <engine/sim/reflection.hpp>

#include <ankerl/unordered_dense.h>
#include <entt/entity/registry.hpp>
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

} // namespace engine::sim
