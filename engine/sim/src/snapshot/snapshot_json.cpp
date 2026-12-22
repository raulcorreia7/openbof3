#include <engine/sim/snapshot.hpp>

#include "snapshot_format.hpp"

#include <algorithm>
#include <iomanip>
#include <simdjson.h>
#include <sstream>

namespace engine::sim {

namespace {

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

} // namespace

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
    if (json.empty()) return false;
    const simdjson::padded_string padded{json};
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if (parser.parse(padded).get(root) != simdjson::SUCCESS) return false;

    StrView hex;
    if (root["payload_hex"].get_string().get(hex) != simdjson::SUCCESS) return false;

    std::vector<byte> raw;
    if (!hex_to_bytes(hex, raw)) return false;
    return load_world_binary(registry, ByteSpan{raw.data(), raw.size()}, dyn, mod_saves);
}

} // namespace engine::sim
