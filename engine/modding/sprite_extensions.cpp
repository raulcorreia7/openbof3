#include <engine/core/json/json.hpp>
#include <engine/modding/sprite_extensions.hpp>

#include <algorithm>
#include <limits>
#include <utility>
#include <vector>

namespace modding {

namespace {

constexpr u64 kSupportedSchemaVersion = 1u;
constexpr u64 kMinTileDimension = 1u;
constexpr usize kMaxExtensionsJsonBytes = usize{4u} * core::kBytesPerMiB;
constexpr StrView kSpriteExtensionsRootDir = "media/sprite_extensions";
constexpr StrView kExtensionsManifestName = "extensions.json";
constexpr StrView kParentDirToken = "..";
constexpr StrView kCurrentDirToken = ".";

[[nodiscard]] bool IsSafeRelativePath(StrView path) noexcept {
    if (path.empty()) return false;
    if (path.front() == '/') return false;
    if (path.find('\0') != StrView::npos) return false;
    if (path.find('\\') != StrView::npos) return false;
    if (path.find(kParentDirToken) != StrView::npos) return false;
    return true;
}

[[nodiscard]] bool IsSafePackName(StrView pack_name) noexcept {
    if (!IsSafeRelativePath(pack_name)) return false;
    if (pack_name.find('/') != StrView::npos) return false;
    if (pack_name == kCurrentDirToken) return false;
    return true;
}

[[nodiscard]] Expected<u16, Str> ParseU16Field(const core::json::Value& obj, StrView key) {
    const auto* field = obj.find(key);
    if (field == nullptr) {
        return std::unexpected(Str{"missing integer field '"} + Str{key} + "'");
    }
    const auto val = field->AsU64();
    if (!val || *val > static_cast<u64>(std::numeric_limits<u16>::max())) {
        return std::unexpected(Str{"field '"} + Str{key} + "' must be a uint16 integer");
    }
    return static_cast<u16>(*val);
}

[[nodiscard]] Expected<i32, Str> ParseI32Field(const core::json::Value& obj, StrView key) {
    const auto* field = obj.find(key);
    if (field == nullptr) {
        return std::unexpected(Str{"missing integer field '"} + Str{key} + "'");
    }
    const auto val = field->AsI64();
    if (!val || *val < static_cast<i64>(std::numeric_limits<i32>::min()) ||
        *val > static_cast<i64>(std::numeric_limits<i32>::max())) {
        return std::unexpected(Str{"field '"} + Str{key} + "' must be an int32 integer");
    }
    return static_cast<i32>(*val);
}

[[nodiscard]] Expected<u32, Str> ParsePositiveU32Field(const core::json::Value& obj, StrView key) {
    const auto* field = obj.find(key);
    if (field == nullptr) {
        return std::unexpected(Str{"missing positive integer field '"} + Str{key} + "'");
    }
    const auto val = field->AsU64();
    if (!val || *val < kMinTileDimension || *val > static_cast<u64>(std::numeric_limits<u32>::max())) {
        return std::unexpected(Str{"field '"} + Str{key} + "' must be a positive uint32 integer");
    }
    return static_cast<u32>(*val);
}

[[nodiscard]] Expected<Str, Str> ParseNonEmptyStringField(const core::json::Value& obj, StrView key) {
    const auto* field = obj.find(key);
    if (field == nullptr) {
        return std::unexpected(Str{"missing string field '"} + Str{key} + "'");
    }
    const auto text = field->AsString();
    if (!text || text->empty() || text->find('\0') != StrView::npos) {
        return std::unexpected(Str{"field '"} + Str{key} + "' must be a non-empty string without NUL bytes");
    }
    return Str{*text};
}

[[nodiscard]] Expected<Str, Str> ParseSafePathField(const core::json::Value& obj, StrView key) {
    auto value = ParseNonEmptyStringField(obj, key);
    if (!value) return std::unexpected(std::move(value.error()));
    if (!IsSafeRelativePath(*value)) {
        return std::unexpected(Str{"unsafe path in field '"} + Str{key} + "'");
    }
    return value;
}

[[nodiscard]] Expected<SpriteJointBox, Str> ParseJointBox(const core::json::Value& val, StrView field_name) {
    if (!val.IsObject()) {
        return std::unexpected(Str{"field '"} + Str{field_name} + "' must be an object");
    }
    auto u = ParseU16Field(val, "u");
    if (!u) return std::unexpected(Str{field_name} + "." + u.error());
    auto v = ParseU16Field(val, "v");
    if (!v) return std::unexpected(Str{field_name} + "." + v.error());
    auto size = ParseU16Field(val, "size");
    if (!size) return std::unexpected(Str{field_name} + "." + size.error());
    return SpriteJointBox{*u, *v, *size};
}

[[nodiscard]] Expected<std::vector<u32>, Str> ParseAreas(const core::json::Value& root) {
    const auto* areas_val = root.find("areas");
    if (areas_val == nullptr || !areas_val->IsArray()) {
        return std::unexpected(Str{"missing or non-array field 'areas'"});
    }
    const auto* arr = areas_val->AsArray();
    std::vector<u32> areas;
    areas.reserve(arr->size());
    for (const auto& entry : *arr) {
        const auto area_id = entry.AsU64();
        if (!area_id || *area_id > static_cast<u64>(std::numeric_limits<u32>::max())) {
            return std::unexpected(Str{"'areas' entries must be non-negative uint32 integers"});
        }
        areas.push_back(static_cast<u32>(*area_id));
    }
    return areas;
}

[[nodiscard]] Expected<SpriteExtensionTile, Str> ParseTile(const core::json::Value& obj) {
    if (!obj.IsObject()) {
        return std::unexpected(Str{"tile entry must be a JSON object"});
    }
    auto id = ParseNonEmptyStringField(obj, "id");
    if (!id) return std::unexpected(std::move(id.error()));
    const auto* parent_val = obj.find("parent_joint");
    if (parent_val == nullptr) {
        return std::unexpected(Str{"tile missing required object 'parent_joint'"});
    }
    auto parent_joint = ParseJointBox(*parent_val, "parent_joint");
    if (!parent_joint) return std::unexpected(std::move(parent_joint.error()));

    Opt<SpriteJointBox> unless_present;
    if (const auto* unless_val = obj.find("unless_present"); unless_val != nullptr && !unless_val->IsNull()) {
        auto parsed_unless = ParseJointBox(*unless_val, "unless_present");
        if (!parsed_unless) return std::unexpected(std::move(parsed_unless.error()));
        unless_present = *parsed_unless;
    }

    auto rel_x = ParseI32Field(obj, "rel_x");
    if (!rel_x) return std::unexpected(std::move(rel_x.error()));
    auto rel_y = ParseI32Field(obj, "rel_y");
    if (!rel_y) return std::unexpected(std::move(rel_y.error()));
    auto w = ParsePositiveU32Field(obj, "w");
    if (!w) return std::unexpected(std::move(w.error()));
    auto h = ParsePositiveU32Field(obj, "h");
    if (!h) return std::unexpected(std::move(h.error()));
    auto file_1x = ParseSafePathField(obj, "file_1x");
    if (!file_1x) return std::unexpected(std::move(file_1x.error()));
    auto file_4x = ParseSafePathField(obj, "file_4x");
    if (!file_4x) return std::unexpected(std::move(file_4x.error()));

    return SpriteExtensionTile{
        std::move(*id), *parent_joint, unless_present, *rel_x, *rel_y, *w, *h, std::move(*file_1x), std::move(*file_4x),
    };
}

} // namespace

StrView SpriteExtensionTile::SelectFile(bool high_res) const noexcept {
    return high_res ? StrView{file_4x} : StrView{file_1x};
}

Expected<SpriteExtensionPack, Str> ParseSpriteExtensionsJson(StrView pack_name, StrView json_text) {
    if (!IsSafePackName(pack_name)) {
        return std::unexpected(Str{"unsafe or empty sprite extension pack name"});
    }
    auto parsed = core::json::ParseText(json_text);
    if (!parsed) {
        return std::unexpected(Str{"invalid sprite extensions JSON: "} + parsed.error());
    }
    if (!parsed->IsObject()) {
        return std::unexpected(Str{"sprite extensions root must be a JSON object"});
    }
    const auto* schema_val = parsed->find("schema");
    if (schema_val == nullptr) {
        return std::unexpected(Str{"missing required integer field 'schema'"});
    }
    const auto schema = schema_val->AsU64();
    if (!schema || *schema != kSupportedSchemaVersion) {
        return std::unexpected(Str{"unsupported or non-integer 'schema' version"});
    }

    auto areas = ParseAreas(*parsed);
    if (!areas) return std::unexpected(std::move(areas.error()));

    const auto* tiles_val = parsed->find("tiles");
    if (tiles_val == nullptr || !tiles_val->IsArray()) {
        return std::unexpected(Str{"missing or non-array field 'tiles'"});
    }
    const auto* tiles_arr = tiles_val->AsArray();
    std::vector<SpriteExtensionTile> tiles;
    tiles.reserve(tiles_arr->size());
    for (const auto& item : *tiles_arr) {
        auto tile = ParseTile(item);
        if (!tile) return std::unexpected(std::move(tile.error()));
        tiles.push_back(std::move(*tile));
    }

    return SpriteExtensionPack{Str{pack_name}, std::move(*areas), std::move(tiles)};
}

Expected<usize, Str> SpriteExtensionRegistry::LoadFromVfs(const io::Vfs& vfs) {
    const auto listed = vfs.List(kSpriteExtensionsRootDir);
    if (!listed) {
        if (listed.error() == io::VfsError::NotFound) return usize{0u};
        return std::unexpected(Str{"failed to list "} + Str{kSpriteExtensionsRootDir} + ": " +
                               Str{io::VfsErrorName(listed.error())});
    }

    std::vector<Str> pack_names;
    for (const io::DirEntry& entry : *listed) {
        if (entry.directory) pack_names.push_back(entry.name);
    }
    std::ranges::sort(pack_names);

    std::vector<SpriteExtensionPack> staged;
    staged.reserve(pack_names.size());
    for (const Str& pack_name : pack_names) {
        const Str manifest_path = Str{kSpriteExtensionsRootDir} + "/" + pack_name + "/" + Str{kExtensionsManifestName};
        const auto text = io::ReadText(vfs, manifest_path, kMaxExtensionsJsonBytes);
        if (!text) {
            if (text.error() == io::VfsError::NotFound) continue;
            return std::unexpected(Str{"failed to read "} + manifest_path + ": " + Str{io::VfsErrorName(text.error())});
        }
        auto pack = ParseSpriteExtensionsJson(pack_name, *text);
        if (!pack) {
            return std::unexpected(manifest_path + ": " + pack.error());
        }
        staged.push_back(std::move(*pack));
    }

    const usize loaded = staged.size();
    for (auto& pack : staged) {
        RegisterPack(std::move(pack));
    }
    return loaded;
}

void SpriteExtensionRegistry::RegisterPack(SpriteExtensionPack pack) {
    const usize area_count = pack.areas.size();
    for (usize i = 0u; i < area_count; ++i) {
        const bool last_area = (i + 1u) == area_count;
        AreaEntries& area = m_areas[pack.areas[i]];
        for (SpriteExtensionTile& tile : pack.tiles) {
            const auto it = area.index_by_id.find(StrView{tile.id});
            if (it != area.index_by_id.end()) {
                area.tiles[it->second] = last_area ? std::move(tile) : tile;
            } else {
                const usize idx = area.tiles.size();
                area.tiles.push_back(last_area ? std::move(tile) : tile);
                area.index_by_id.emplace(area.tiles[idx].id, idx);
            }
        }
    }
    ++m_pack_count;
}

std::vector<const SpriteExtensionTile*>
SpriteExtensionRegistry::QueryActiveTiles(u32 area_id, SpriteJointBox parent_joint,
                                          Span<const SpriteJointBox> present_joints) const {
    std::vector<const SpriteExtensionTile*> active;
    const auto it = m_areas.find(area_id);
    if (it == m_areas.end()) return active;

    for (const SpriteExtensionTile& tile : it->second.tiles) {
        if (tile.parent_joint != parent_joint) continue;
        if (tile.unless_present.has_value() &&
            std::ranges::find(present_joints, *tile.unless_present) != present_joints.end()) {
            continue;
        }
        active.push_back(&tile);
    }
    return active;
}

} // namespace modding
