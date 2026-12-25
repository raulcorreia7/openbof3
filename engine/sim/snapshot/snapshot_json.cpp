#include <engine/core/json/json.hpp>
#include <engine/sim/snapshot.hpp>

#include "snapshot_format.hpp"

#include <algorithm>

namespace sim {

using namespace core;

namespace {

constexpr u32 kBitsPerHexNibble = 4u;
constexpr u8 kLowNibbleMask = 0x0Fu;
constexpr i32 kHexAlphaOffset = 10;

[[nodiscard]] Str BytesToHex(ByteSpan bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    Str out;
    out.reserve(bytes.size() * 2);
    for (const byte b : bytes) {
        const u8 v = static_cast<u8>(b);
        out.push_back(kHex[v >> kBitsPerHexNibble]);
        out.push_back(kHex[v & kLowNibbleMask]);
    }
    return out;
}

[[nodiscard]] bool HexToBytes(StrView hex, std::vector<byte>& out) {
    if ((hex.size() % 2) != 0) return false;
    out.resize(hex.size() / 2);
    auto nibble = [](char c) -> i32 {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return kHexAlphaOffset + (c - 'a');
        if (c >= 'A' && c <= 'F') return kHexAlphaOffset + (c - 'A');
        return -1;
    };
    for (usize i = 0; i < out.size(); ++i) {
        const i32 hi = nibble(hex[i * 2]);
        const i32 lo = nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<byte>((static_cast<u32>(hi) << kBitsPerHexNibble) | static_cast<u32>(lo));
    }
    return true;
}

} // namespace

Str SaveWorldJson(const entt::registry& registry, const DynamicPodStorage* dyn, const ModSaveStore* mod_saves) {
    const WorldSnapshotBinary bin = SaveWorldBinary(registry, dyn, mod_saves);
    const auto* ent_storage = registry.storage<entt::entity>();
    const usize ent_count = ent_storage != nullptr ? ent_storage->free_list() : 0u;

    json::Writer writer;
    writer.BeginObject()
        .Key("format")
        .value("open_world_snapshot")
        .Key("version")
        .value(kSnapshotVersion)
        .Key("entity_count")
        .value(ent_count)
        .Key("saves")
        .BeginObject()
        .Key("mods")
        .BeginObject();

    if (mod_saves != nullptr) {
        std::vector<Str> keys;
        keys.reserve(mod_saves->blobs.size());
        for (const auto& [k, _] : mod_saves->blobs) keys.push_back(k);
        std::ranges::sort(keys);
        for (const Str& key : keys) {
            const auto& blob = mod_saves->blobs.at(key);
            writer.Key(key).value(BytesToHex(ByteSpan{blob.data(), blob.size()}));
        }
    }

    writer.EndObject().EndObject().Key("payload_hex").value(BytesToHex(ByteSpan{bin.bytes.data(), bin.bytes.size()}));
    writer.EndObject();
    return writer.Take();
}

bool LoadWorldJson(entt::registry& registry, StrView json_text, DynamicPodStorage* dyn, ModSaveStore* mod_saves) {
    const auto root = json::ParseText(json_text);
    if (!root) return false;
    const json::Value* payload = root->find("payload_hex");
    if (payload == nullptr) return false;
    const Opt<StrView> hex = payload->AsString();
    if (!hex) return false;

    std::vector<byte> raw;
    if (!HexToBytes(*hex, raw)) return false;
    return LoadWorldBinary(registry, ByteSpan{raw.data(), raw.size()}, dyn, mod_saves);
}

} // namespace sim
