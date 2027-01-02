#pragma once

// Generic data-driven Sprite Composition & Override registry (media/sprite_extensions/<pack>/extensions.json).
// Backwards-compatible with schema 1 and supports schema 2 composition ops (attach, replace, suppress),
// multi-frame animation, flip-aware sub-pixel stitched anchoring, explicit Z-order layering, and
// lighting/shadow/palette/PBR material inheritance.

#include <engine/core/hash.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

namespace modding {

struct SpriteJointBox {
    u16 u = 0u;
    u16 v = 0u;
    u16 size = 0u;
    constexpr bool operator==(const SpriteJointBox&) const noexcept = default;
};

enum class SpriteCompositionOp : u8 {
    Attach = 0u,
    Replace = 1u,
    Suppress = 2u,
};

enum class SpriteLayerOrder : u8 {
    Behind = 0u,
    Front = 1u,
    Overlay = 2u,
};

struct SpriteAnchorDesc {
    f32 subpixel_x = 0.0f;
    f32 subpixel_y = 0.0f;
    f32 anchor_x = 0.0f;
    f32 anchor_y = 0.0f;
    bool mirror_x_on_flip = true;
    bool mirror_y_on_flip = false;
    bool flip_texture_with_parent = true;
};

struct SpriteAnimDesc {
    u32 frame_count = 1u;
    u32 columns = 0u;
    f32 fps = 0.0f;
    bool loop = true;
    std::vector<Str> frames_1x{};
    std::vector<Str> frames_4x{};
};

struct SpriteMaterialInheritance {
    bool inherit_lighting = true;
    bool inherit_shadow = true;
    bool inherit_palette = true;
    bool inherit_pbr = true;
    Str normal_map{};
    Str orm_map{};
    Str emissive_map{};
};

struct SpriteExtensionTile {
    Str id;
    SpriteJointBox parent_joint;
    Opt<SpriteJointBox> unless_present;
    i32 rel_x = 0;
    i32 rel_y = 0;
    u32 w = 0u;
    u32 h = 0u;
    Str file_1x;
    Str file_4x;
    Str script_path{};
    Str hook_fn{};
    f32 z_bias = 0.0f;
    Str blend_mode{"alpha"};
    SpriteCompositionOp op = SpriteCompositionOp::Attach;
    SpriteLayerOrder layer_order = SpriteLayerOrder::Front;
    SpriteAnchorDesc anchor{};
    SpriteAnimDesc anim{};
    SpriteMaterialInheritance material{};
    u64 pack_id = 0u;

    [[nodiscard]] u64 TextureId(StrView file) const noexcept {
        if (file.empty()) return 0u;
        const u64 file_id = core::Fnv1a64Str(file);
        return pack_id == 0u ? file_id : core::Fnv1a64MixU64(pack_id, file_id);
    }

    [[nodiscard]] StrView SelectFile(bool high_res) const noexcept;
    [[nodiscard]] StrView SelectFrameFile(bool high_res, u32 frame_index) const noexcept;
};

struct SpriteExtensionTransform {
    const SpriteExtensionTile* tile = nullptr;
    i32 offset_x = 0;
    i32 offset_y = 0;
    f32 scale_x = 1.0f;
    f32 scale_y = 1.0f;
    f32 alpha = 1.0f;
    f32 z_bias = 0.0f;
    bool visible = true;
};

using SpriteExtensionScriptHook = std::function<void(const SpriteExtensionTile&, f64, SpriteExtensionTransform&)>;

struct SpriteCompositionInput {
    u32 area_id = 0u;
    SpriteJointBox parent_joint{};
    Span<const SpriteJointBox> present_joints{};
    f32 parent_width = 0.0f;
    f32 parent_height = 0.0f;
    bool parent_flip_x = false;
    bool parent_flip_y = false;
    f64 anim_time_sec = 0.0;
    bool high_res = true;
};

// Transforms borrow tiles until the next registry change. The caller owns the vector's reusable storage.
struct SpriteCompositionPlan {
    bool suppress_parent = false;
    std::vector<SpriteExtensionTransform> transforms;
};

struct SpriteLayerPlacement {
    StrView active_file{};
    u32 frame_index = 0u;
    f32 uv_min_x = 0.0f;
    f32 uv_min_y = 0.0f;
    f32 uv_max_x = 1.0f;
    f32 uv_max_y = 1.0f;
    f32 stitched_x = 0.0f;
    f32 stitched_y = 0.0f;
    bool flip_x = false;
    bool flip_y = false;
};

struct SpriteCompositionLayer {
    const SpriteExtensionTile* tile = nullptr;
    SpriteCompositionOp op = SpriteCompositionOp::Attach;
    SpriteLayerOrder layer_order = SpriteLayerOrder::Front;
    StrView active_file{};
    u32 frame_index = 0u;
    f32 uv_min_x = 0.0f;
    f32 uv_min_y = 0.0f;
    f32 uv_max_x = 1.0f;
    f32 uv_max_y = 1.0f;
    f32 stitched_x = 0.0f;
    f32 stitched_y = 0.0f;
    f32 scale_x = 1.0f;
    f32 scale_y = 1.0f;
    f32 alpha = 1.0f;
    f32 z_bias = 0.0f;
    bool flip_x = false;
    bool flip_y = false;
    SpriteMaterialInheritance material{};
};

struct SpriteCompositionResult {
    bool suppress_parent = false;
    std::vector<SpriteCompositionLayer> layers{};
};

struct SpriteExtensionPack {
    Str pack_name;
    std::vector<u32> areas;
    std::vector<SpriteExtensionTile> tiles;
};

[[nodiscard]] inline Expected<SpriteExtensionPack, Str> ParseSpriteExtensionsJson(StrView pack_name, StrView json_text);

class SpriteExtensionRegistry {
public:
    void Clear() noexcept {
        m_areas.clear();
        m_pack_count = 0u;
    }

    inline Expected<usize, Str> LoadFromVfs(const io::Vfs& vfs);
    inline void RegisterPack(SpriteExtensionPack pack);

    [[nodiscard]] inline std::vector<const SpriteExtensionTile*>
    QueryActiveTiles(u32 area_id, SpriteJointBox parent_joint, Span<const SpriteJointBox> present_joints) const;

    [[nodiscard]] inline std::vector<SpriteExtensionTransform>
    ResolveActiveTransforms(u32 area_id, SpriteJointBox parent_joint, Span<const SpriteJointBox> present_joints,
                            f64 anim_time_sec, const SpriteExtensionScriptHook& script_hook = {}) const;

    [[nodiscard]] SpriteCompositionResult ResolveComposition(const SpriteCompositionInput& input,
                                                             const SpriteExtensionScriptHook& script_hook = {}) const;

    inline void PlanComposition(const SpriteCompositionInput& input, SpriteCompositionPlan& plan,
                                const SpriteExtensionScriptHook& script_hook = {}) const;

    [[nodiscard]] usize PackCount() const noexcept { return m_pack_count; }

private:
    template <typename Visit>
    void ForEachActiveTile(u32 area_id, SpriteJointBox parent_joint, Span<const SpriteJointBox> present_joints,
                           Visit&& visit) const;

    struct AreaEntries {
        std::vector<SpriteExtensionTile> tiles;
        StringMap<usize> index_by_id;
    };

    ankerl::unordered_dense::map<u32, AreaEntries> m_areas;
    usize m_pack_count = 0u;
};

namespace sprite_ext_internal {

inline constexpr u64 kMinSpriteExtSchemaVersion = 1u;
inline constexpr u64 kMaxSpriteExtSchemaVersion = 2u;
inline constexpr u64 kMinSpriteExtTileDimension = 1u;
inline constexpr usize kMaxSpriteExtJsonBytes = std::numeric_limits<usize>::max();
inline constexpr StrView kSpriteExtRootDir = "media/sprite_extensions";
inline constexpr StrView kSpriteExtManifestName = "extensions.json";
inline constexpr StrView kSpriteExtParentDirToken = "..";
inline constexpr StrView kSpriteExtCurrentDirToken = ".";

[[nodiscard]] inline bool IsSafeSpriteExtRelativePath(StrView path) noexcept {
    if (path.empty()) return false;
    if (path.front() == '/') return false;
    if (path.find('\0') != StrView::npos) return false;
    if (path.find('\\') != StrView::npos) return false;
    if (path.find(kSpriteExtParentDirToken) != StrView::npos) return false;
    return true;
}

[[nodiscard]] inline bool IsSafeSpriteExtPackName(StrView pack_name) noexcept {
    if (!IsSafeSpriteExtRelativePath(pack_name)) return false;
    if (pack_name.find('/') != StrView::npos) return false;
    if (pack_name == kSpriteExtCurrentDirToken) return false;
    return true;
}

[[nodiscard]] inline Expected<u16, Str> ParseSpriteExtU16(const core::json::Value& obj, StrView key) {
    const auto* field = obj.find(key);
    if (field == nullptr) return std::unexpected(Str{"missing integer field '"} + Str{key} + "'");
    const auto val = field->AsU64();
    if (!val || *val > static_cast<u64>(std::numeric_limits<u16>::max())) {
        return std::unexpected(Str{"field '"} + Str{key} + "' must be a uint16 integer");
    }
    return static_cast<u16>(*val);
}

[[nodiscard]] inline Expected<i32, Str> ParseSpriteExtI32(const core::json::Value& obj, StrView key) {
    const auto* field = obj.find(key);
    if (field == nullptr) return std::unexpected(Str{"missing integer field '"} + Str{key} + "'");
    const auto val = field->AsI64();
    if (!val || *val < static_cast<i64>(std::numeric_limits<i32>::min()) ||
        *val > static_cast<i64>(std::numeric_limits<i32>::max())) {
        return std::unexpected(Str{"field '"} + Str{key} + "' must be an int32 integer");
    }
    return static_cast<i32>(*val);
}

[[nodiscard]] inline Expected<u32, Str> ParseSpriteExtPositiveU32(const core::json::Value& obj, StrView key) {
    const auto* field = obj.find(key);
    if (field == nullptr) return std::unexpected(Str{"missing positive integer field '"} + Str{key} + "'");
    const auto val = field->AsU64();
    if (!val || *val < kMinSpriteExtTileDimension || *val > static_cast<u64>(std::numeric_limits<u32>::max())) {
        return std::unexpected(Str{"field '"} + Str{key} + "' must be a positive uint32 integer");
    }
    return static_cast<u32>(*val);
}

[[nodiscard]] inline Expected<Str, Str> ParseSpriteExtNonEmptyString(const core::json::Value& obj, StrView key) {
    const auto* field = obj.find(key);
    if (field == nullptr) return std::unexpected(Str{"missing string field '"} + Str{key} + "'");
    const auto text = field->AsString();
    if (!text || text->empty() || text->find('\0') != StrView::npos) {
        return std::unexpected(Str{"field '"} + Str{key} + "' must be a non-empty string without NUL bytes");
    }
    return Str{*text};
}

[[nodiscard]] inline Expected<Str, Str> ParseSpriteExtSafePath(const core::json::Value& obj, StrView key) {
    auto value = ParseSpriteExtNonEmptyString(obj, key);
    if (!value) return std::unexpected(std::move(value.error()));
    if (!IsSafeSpriteExtRelativePath(*value)) {
        return std::unexpected(Str{"unsafe path in field '"} + Str{key} + "'");
    }
    return value;
}

[[nodiscard]] inline Expected<Str, Str> ParseSpriteExtOptionalSafePath(const core::json::Value& obj, StrView key) {
    const auto* field = obj.find(key);
    if (field == nullptr || field->IsNull()) return Str{};
    return ParseSpriteExtSafePath(obj, key);
}

[[nodiscard]] inline Expected<std::vector<Str>, Str> ParseSpriteExtOptionalSafePathArray(const core::json::Value& obj,
                                                                                         StrView key) {
    const auto* field = obj.find(key);
    if (field == nullptr || field->IsNull()) return std::vector<Str>{};
    if (!field->IsArray()) return std::unexpected(Str{"field '"} + Str{key} + "' must be an array");
    std::vector<Str> out;
    const auto* arr = field->AsArray();
    out.reserve(arr->size());
    for (const auto& entry : *arr) {
        const auto text = entry.AsString();
        if (!text || !IsSafeSpriteExtRelativePath(*text)) {
            return std::unexpected(Str{"unsafe or invalid path in array '"} + Str{key} + "'");
        }
        out.emplace_back(*text);
    }
    return out;
}

[[nodiscard]] inline bool ReadSpriteExtOptionalBool(const core::json::Value& obj, StrView key, bool fallback) noexcept {
    const auto* field = obj.find(key);
    if (field == nullptr || field->IsNull()) return fallback;
    return field->AsBool().value_or(fallback);
}

[[nodiscard]] inline f32 ReadSpriteExtOptionalF32(const core::json::Value& obj, StrView key, f32 fallback) noexcept {
    const auto* field = obj.find(key);
    if (field == nullptr || field->IsNull()) return fallback;
    if (const auto v = field->AsF64(); v.has_value()) return static_cast<f32>(*v);
    return fallback;
}

[[nodiscard]] inline Expected<SpriteJointBox, Str> ParseSpriteExtJointBox(const core::json::Value& val,
                                                                          StrView field_name) {
    if (!val.IsObject()) return std::unexpected(Str{"field '"} + Str{field_name} + "' must be an object");
    auto u = ParseSpriteExtU16(val, "u");
    if (!u) return std::unexpected(Str{field_name} + "." + u.error());
    auto v = ParseSpriteExtU16(val, "v");
    if (!v) return std::unexpected(Str{field_name} + "." + v.error());
    auto size = ParseSpriteExtU16(val, "size");
    if (!size) return std::unexpected(Str{field_name} + "." + size.error());
    return SpriteJointBox{*u, *v, *size};
}

[[nodiscard]] inline Expected<SpriteCompositionOp, Str> ParseSpriteExtCompOp(const core::json::Value& obj) {
    const auto* field = obj.find("op");
    if (field == nullptr || field->IsNull()) return SpriteCompositionOp::Attach;
    const auto text = field->AsString();
    if (!text) return std::unexpected(Str{"field 'op' must be a string"});
    if (*text == "attach") return SpriteCompositionOp::Attach;
    if (*text == "replace") return SpriteCompositionOp::Replace;
    if (*text == "suppress") return SpriteCompositionOp::Suppress;
    return std::unexpected(Str{"unsupported composition op '"} + Str{*text} + "'");
}

[[nodiscard]] inline Expected<SpriteLayerOrder, Str> ParseSpriteExtLayerOrder(const core::json::Value& obj) {
    const auto* field = obj.find("layer");
    if (field == nullptr) field = obj.find("z_order");
    if (field == nullptr || field->IsNull()) return SpriteLayerOrder::Front;
    const auto text = field->AsString();
    if (!text) return std::unexpected(Str{"field 'layer' must be a string"});
    if (*text == "behind") return SpriteLayerOrder::Behind;
    if (*text == "front") return SpriteLayerOrder::Front;
    if (*text == "overlay") return SpriteLayerOrder::Overlay;
    return std::unexpected(Str{"unsupported layer order '"} + Str{*text} + "'");
}

[[nodiscard]] inline SpriteAnchorDesc ParseSpriteExtOptionalAnchor(const core::json::Value& obj) noexcept {
    SpriteAnchorDesc anchor{};
    anchor.subpixel_x = ReadSpriteExtOptionalF32(obj, "subpixel_x", 0.0f);
    anchor.subpixel_y = ReadSpriteExtOptionalF32(obj, "subpixel_y", 0.0f);
    anchor.anchor_x = ReadSpriteExtOptionalF32(obj, "anchor_x", 0.0f);
    anchor.anchor_y = ReadSpriteExtOptionalF32(obj, "anchor_y", 0.0f);
    anchor.mirror_x_on_flip = ReadSpriteExtOptionalBool(obj, "mirror_x_on_flip", true);
    anchor.mirror_y_on_flip = ReadSpriteExtOptionalBool(obj, "mirror_y_on_flip", false);
    anchor.flip_texture_with_parent = ReadSpriteExtOptionalBool(obj, "flip_texture_with_parent", true);
    if (const auto* sub = obj.find("anchor"); sub != nullptr && sub->IsObject()) {
        anchor.subpixel_x = ReadSpriteExtOptionalF32(*sub, "subpixel_x", anchor.subpixel_x);
        anchor.subpixel_y = ReadSpriteExtOptionalF32(*sub, "subpixel_y", anchor.subpixel_y);
        anchor.anchor_x = ReadSpriteExtOptionalF32(*sub, "x", anchor.anchor_x);
        anchor.anchor_y = ReadSpriteExtOptionalF32(*sub, "y", anchor.anchor_y);
        anchor.mirror_x_on_flip = ReadSpriteExtOptionalBool(*sub, "mirror_x_on_flip", anchor.mirror_x_on_flip);
        anchor.mirror_y_on_flip = ReadSpriteExtOptionalBool(*sub, "mirror_y_on_flip", anchor.mirror_y_on_flip);
        anchor.flip_texture_with_parent =
            ReadSpriteExtOptionalBool(*sub, "flip_texture_with_parent", anchor.flip_texture_with_parent);
    }
    return anchor;
}

[[nodiscard]] inline Expected<SpriteAnimDesc, Str> ParseSpriteExtOptionalAnim(const core::json::Value& obj) {
    SpriteAnimDesc anim{};
    const auto* sub = obj.find("anim");
    const core::json::Value& src = (sub != nullptr && sub->IsObject()) ? *sub : obj;
    if (const auto* fc = src.find("frame_count"); fc != nullptr && !fc->IsNull()) {
        const auto val = fc->AsU64();
        if (!val || *val < 1u || *val > static_cast<u64>(std::numeric_limits<u32>::max())) {
            return std::unexpected(Str{"field 'frame_count' must be a positive uint32 integer"});
        }
        anim.frame_count = static_cast<u32>(*val);
    }
    if (const auto* cols = src.find("columns"); cols != nullptr && !cols->IsNull()) {
        if (const auto val = cols->AsU64(); val.has_value() && *val <= std::numeric_limits<u32>::max()) {
            anim.columns = static_cast<u32>(*val);
        }
    }
    anim.fps = std::max(0.0f, ReadSpriteExtOptionalF32(src, "fps", 0.0f));
    anim.loop = ReadSpriteExtOptionalBool(src, "loop", true);

    auto f1 = ParseSpriteExtOptionalSafePathArray(src, "frames_1x");
    if (!f1) return std::unexpected(std::move(f1.error()));
    auto f4 = ParseSpriteExtOptionalSafePathArray(src, "frames_4x");
    if (!f4) return std::unexpected(std::move(f4.error()));
    anim.frames_1x = std::move(*f1);
    anim.frames_4x = std::move(*f4);
    const usize max_list = std::max(anim.frames_1x.size(), anim.frames_4x.size());
    if (max_list > static_cast<usize>(anim.frame_count)) {
        anim.frame_count = static_cast<u32>(max_list);
    }
    return anim;
}

[[nodiscard]] inline Expected<SpriteMaterialInheritance, Str>
ParseSpriteExtOptionalMaterial(const core::json::Value& obj) {
    SpriteMaterialInheritance mat{};
    const auto* sub = obj.find("material");
    const core::json::Value& src = (sub != nullptr && sub->IsObject()) ? *sub : obj;
    mat.inherit_lighting = ReadSpriteExtOptionalBool(src, "inherit_lighting", true);
    mat.inherit_shadow = ReadSpriteExtOptionalBool(src, "inherit_shadow", true);
    mat.inherit_palette = ReadSpriteExtOptionalBool(src, "inherit_palette", true);
    mat.inherit_pbr = ReadSpriteExtOptionalBool(src, "inherit_pbr", true);
    auto normal = ParseSpriteExtOptionalSafePath(src, "normal_map");
    if (!normal) return std::unexpected(std::move(normal.error()));
    auto orm = ParseSpriteExtOptionalSafePath(src, "orm_map");
    if (!orm) return std::unexpected(std::move(orm.error()));
    auto emissive = ParseSpriteExtOptionalSafePath(src, "emissive_map");
    if (!emissive) return std::unexpected(std::move(emissive.error()));
    mat.normal_map = std::move(*normal);
    mat.orm_map = std::move(*orm);
    mat.emissive_map = std::move(*emissive);
    return mat;
}

[[nodiscard]] inline Expected<std::vector<u32>, Str> ParseSpriteExtAreas(const core::json::Value& root) {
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

[[nodiscard]] inline Expected<void, Str> ParseSpriteExtTileGeometryAndFiles(const core::json::Value& obj,
                                                                            SpriteExtensionTile& tile) {
    if (tile.op == SpriteCompositionOp::Suppress) {
        if (obj.find("rel_x") != nullptr) {
            auto rx = ParseSpriteExtI32(obj, "rel_x");
            if (!rx) return std::unexpected(std::move(rx.error()));
            tile.rel_x = *rx;
        }
        if (obj.find("rel_y") != nullptr) {
            auto ry = ParseSpriteExtI32(obj, "rel_y");
            if (!ry) return std::unexpected(std::move(ry.error()));
            tile.rel_y = *ry;
        }
        return {};
    }
    auto rel_x = ParseSpriteExtI32(obj, "rel_x");
    if (!rel_x) return std::unexpected(std::move(rel_x.error()));
    auto rel_y = ParseSpriteExtI32(obj, "rel_y");
    if (!rel_y) return std::unexpected(std::move(rel_y.error()));
    auto w = ParseSpriteExtPositiveU32(obj, "w");
    if (!w) return std::unexpected(std::move(w.error()));
    auto h = ParseSpriteExtPositiveU32(obj, "h");
    if (!h) return std::unexpected(std::move(h.error()));
    auto file_1x = ParseSpriteExtSafePath(obj, "file_1x");
    if (!file_1x) return std::unexpected(std::move(file_1x.error()));
    auto file_4x = ParseSpriteExtSafePath(obj, "file_4x");
    if (!file_4x) return std::unexpected(std::move(file_4x.error()));
    tile.rel_x = *rel_x;
    tile.rel_y = *rel_y;
    tile.w = *w;
    tile.h = *h;
    tile.file_1x = std::move(*file_1x);
    tile.file_4x = std::move(*file_4x);
    return {};
}

[[nodiscard]] inline Expected<SpriteExtensionTile, Str> ParseSpriteExtTile(const core::json::Value& obj) {
    if (!obj.IsObject()) return std::unexpected(Str{"tile entry must be a JSON object"});
    auto id = ParseSpriteExtNonEmptyString(obj, "id");
    if (!id) return std::unexpected(std::move(id.error()));
    const auto* parent_val = obj.find("parent_joint");
    if (parent_val == nullptr) return std::unexpected(Str{"tile missing required object 'parent_joint'"});
    auto parent_joint = ParseSpriteExtJointBox(*parent_val, "parent_joint");
    if (!parent_joint) return std::unexpected(std::move(parent_joint.error()));

    SpriteExtensionTile tile{};
    tile.id = std::move(*id);
    tile.parent_joint = *parent_joint;

    if (const auto* unless_val = obj.find("unless_present"); unless_val != nullptr && !unless_val->IsNull()) {
        auto parsed_unless = ParseSpriteExtJointBox(*unless_val, "unless_present");
        if (!parsed_unless) return std::unexpected(std::move(parsed_unless.error()));
        tile.unless_present = *parsed_unless;
    }

    auto op = ParseSpriteExtCompOp(obj);
    if (!op) return std::unexpected(std::move(op.error()));
    tile.op = *op;

    auto layer = ParseSpriteExtLayerOrder(obj);
    if (!layer) return std::unexpected(std::move(layer.error()));
    tile.layer_order = *layer;

    if (auto geom = ParseSpriteExtTileGeometryAndFiles(obj, tile); !geom) {
        return std::unexpected(std::move(geom.error()));
    }

    auto script = ParseSpriteExtOptionalSafePath(obj, "script");
    if (!script) return std::unexpected(std::move(script.error()));
    tile.script_path = std::move(*script);

    if (const auto* hook_val = obj.find("hook"); hook_val != nullptr && !hook_val->IsNull()) {
        auto parsed_hook = ParseSpriteExtNonEmptyString(obj, "hook");
        if (!parsed_hook) return std::unexpected(std::move(parsed_hook.error()));
        tile.hook_fn = std::move(*parsed_hook);
    }
    tile.z_bias = ReadSpriteExtOptionalF32(obj, "z_bias", 0.0f);
    if (const auto* bm = obj.find("blend_mode"); bm != nullptr && !bm->IsNull()) {
        if (const auto v = bm->AsString(); v.has_value() && !v->empty()) tile.blend_mode = Str{*v};
    }

    tile.anchor = ParseSpriteExtOptionalAnchor(obj);
    auto anim = ParseSpriteExtOptionalAnim(obj);
    if (!anim) return std::unexpected(std::move(anim.error()));
    tile.anim = std::move(*anim);

    auto mat = ParseSpriteExtOptionalMaterial(obj);
    if (!mat) return std::unexpected(std::move(mat.error()));
    tile.material = std::move(*mat);
    return tile;
}

[[nodiscard]] inline u32 ResolveSpriteExtAnimFrameIndex(const SpriteAnimDesc& anim, f64 anim_time_sec) noexcept {
    if (anim.frame_count <= 1u || anim.fps <= 0.0f || anim_time_sec <= 0.0) return 0u;
    const f64 raw = std::floor(anim_time_sec * static_cast<f64>(anim.fps));
    const auto steps = static_cast<u64>(std::max(0.0, raw));
    if (anim.loop) return static_cast<u32>(steps % static_cast<u64>(anim.frame_count));
    return static_cast<u32>(std::min<u64>(steps, static_cast<u64>(anim.frame_count - 1u)));
}

inline void ApplySpriteExtAnimUvRect(const SpriteAnimDesc& anim, bool high_res, u32 frame_index,
                                     SpriteLayerPlacement& layer) noexcept {
    const bool has_per_frame_files = high_res ? !anim.frames_4x.empty() : !anim.frames_1x.empty();
    if (anim.frame_count <= 1u || has_per_frame_files) return;
    const u32 cols = anim.columns > 0u ? anim.columns : anim.frame_count;
    const u32 rows = (anim.frame_count + cols - 1u) / cols;
    const u32 col = frame_index % cols;
    const u32 row = frame_index / cols;
    const f32 inv_cols = 1.0f / static_cast<f32>(cols);
    const f32 inv_rows = 1.0f / static_cast<f32>(rows);
    layer.uv_min_x = static_cast<f32>(col) * inv_cols;
    layer.uv_max_x = static_cast<f32>(col + 1u) * inv_cols;
    layer.uv_min_y = static_cast<f32>(row) * inv_rows;
    layer.uv_max_y = static_cast<f32>(row + 1u) * inv_rows;
}

[[nodiscard]] inline f32 ComputeSpriteExtStitchedAxis(f32 base, f32 parent_extent, u32 tile_extent,
                                                      bool flipped) noexcept {
    if (!flipped) return base;
    if (parent_extent > 0.0f) return parent_extent - base - static_cast<f32>(tile_extent);
    return -base;
}

} // namespace sprite_ext_internal

inline StrView SpriteExtensionTile::SelectFile(bool high_res) const noexcept {
    return high_res ? StrView{file_4x} : StrView{file_1x};
}

inline StrView SpriteExtensionTile::SelectFrameFile(bool high_res, u32 frame_index) const noexcept {
    const auto& list = high_res ? anim.frames_4x : anim.frames_1x;
    if (!list.empty()) {
        return StrView{list[std::min<usize>(frame_index, list.size() - 1u)]};
    }
    return SelectFile(high_res);
}

inline Expected<SpriteExtensionPack, Str> ParseSpriteExtensionsJson(StrView pack_name, StrView json_text) {
    if (!sprite_ext_internal::IsSafeSpriteExtPackName(pack_name)) {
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
    if (!schema || *schema < sprite_ext_internal::kMinSpriteExtSchemaVersion ||
        *schema > sprite_ext_internal::kMaxSpriteExtSchemaVersion) {
        return std::unexpected(Str{"unsupported or non-integer 'schema' version"});
    }

    auto areas = sprite_ext_internal::ParseSpriteExtAreas(*parsed);
    if (!areas) return std::unexpected(std::move(areas.error()));

    const auto* tiles_val = parsed->find("tiles");
    if (tiles_val == nullptr || !tiles_val->IsArray()) {
        return std::unexpected(Str{"missing or non-array field 'tiles'"});
    }
    const auto* tiles_arr = tiles_val->AsArray();
    std::vector<SpriteExtensionTile> tiles;
    tiles.reserve(tiles_arr->size());
    const u64 pack_id = core::Fnv1a64Str(pack_name);
    for (const auto& item : *tiles_arr) {
        auto tile = sprite_ext_internal::ParseSpriteExtTile(item);
        if (!tile) return std::unexpected(std::move(tile.error()));
        tile->pack_id = pack_id;
        tiles.push_back(std::move(*tile));
    }

    return SpriteExtensionPack{Str{pack_name}, std::move(*areas), std::move(tiles)};
}

[[nodiscard]] inline Expected<std::vector<SpriteExtensionPack>, Str> LoadSpriteExtensionPacks(const io::Vfs& vfs) {
    const auto listed = vfs.List(sprite_ext_internal::kSpriteExtRootDir);
    if (!listed) {
        if (listed.error() == io::VfsError::NotFound) return std::vector<SpriteExtensionPack>{};
        return std::unexpected(Str{"failed to list "} + Str{sprite_ext_internal::kSpriteExtRootDir} + ": " +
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
        const Str manifest_path = Str{sprite_ext_internal::kSpriteExtRootDir} + "/" + pack_name + "/" +
                                  Str{sprite_ext_internal::kSpriteExtManifestName};
        const auto text = io::ReadText(vfs, manifest_path, sprite_ext_internal::kMaxSpriteExtJsonBytes);
        if (!text) {
            if (text.error() == io::VfsError::NotFound) continue;
            return std::unexpected(Str{"failed to read "} + manifest_path + ": " + Str{io::VfsErrorName(text.error())});
        }
        auto pack = ParseSpriteExtensionsJson(pack_name, *text);
        if (!pack) return std::unexpected(manifest_path + ": " + pack.error());
        staged.push_back(std::move(*pack));
    }

    return staged;
}

inline Expected<usize, Str> SpriteExtensionRegistry::LoadFromVfs(const io::Vfs& vfs) {
    auto packs = LoadSpriteExtensionPacks(vfs);
    if (!packs) return std::unexpected(std::move(packs.error()));
    for (auto& pack : *packs) RegisterPack(std::move(pack));
    return packs->size();
}

inline void SpriteExtensionRegistry::RegisterPack(SpriteExtensionPack pack) {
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

template <typename Visit>
void SpriteExtensionRegistry::ForEachActiveTile(u32 area_id, SpriteJointBox parent_joint,
                                                Span<const SpriteJointBox> present_joints, Visit&& visit) const {
    const auto it = m_areas.find(area_id);
    if (it == m_areas.end()) return;
    for (const auto& tile : it->second.tiles) {
        if (tile.parent_joint != parent_joint) continue;
        if (tile.unless_present && std::ranges::find(present_joints, *tile.unless_present) != present_joints.end()) {
            continue;
        }
        visit(tile);
    }
}

inline std::vector<const SpriteExtensionTile*>
SpriteExtensionRegistry::QueryActiveTiles(u32 area_id, SpriteJointBox parent_joint,
                                          Span<const SpriteJointBox> present_joints) const {
    std::vector<const SpriteExtensionTile*> active;
    ForEachActiveTile(area_id, parent_joint, present_joints, [&](const auto& tile) { active.push_back(&tile); });
    return active;
}

namespace sprite_ext_internal {
[[nodiscard]] inline SpriteExtensionTransform TransformTile(const SpriteExtensionTile& tile, f64 anim_time_sec,
                                                            const SpriteExtensionScriptHook& script_hook) {
    SpriteExtensionTransform transform{
        .tile = &tile,
        .offset_x = tile.rel_x,
        .offset_y = tile.rel_y,
        .z_bias = tile.z_bias,
    };
    if (script_hook && !tile.script_path.empty()) script_hook(tile, anim_time_sec, transform);
    return transform;
}
} // namespace sprite_ext_internal

inline std::vector<SpriteExtensionTransform>
SpriteExtensionRegistry::ResolveActiveTransforms(u32 area_id, SpriteJointBox parent_joint,
                                                 Span<const SpriteJointBox> present_joints, f64 anim_time_sec,
                                                 const SpriteExtensionScriptHook& script_hook) const {
    const auto tiles = QueryActiveTiles(area_id, parent_joint, present_joints);
    std::vector<SpriteExtensionTransform> out;
    out.reserve(tiles.size());
    for (const auto* tile : tiles) {
        if (tile->op == SpriteCompositionOp::Suppress) continue;
        const auto transform = sprite_ext_internal::TransformTile(*tile, anim_time_sec, script_hook);
        if (transform.visible && transform.alpha > 0.0f) out.push_back(transform);
    }
    return out;
}

inline void SpriteExtensionRegistry::PlanComposition(const SpriteCompositionInput& input, SpriteCompositionPlan& plan,
                                                     const SpriteExtensionScriptHook& script_hook) const {
    plan.suppress_parent = false;
    plan.transforms.clear();
    ForEachActiveTile(input.area_id, input.parent_joint, input.present_joints, [&](const auto& tile) {
        if (tile.op == SpriteCompositionOp::Suppress || tile.op == SpriteCompositionOp::Replace) {
            plan.suppress_parent = true;
        }
        if (tile.op == SpriteCompositionOp::Suppress) return;
        auto transform = sprite_ext_internal::TransformTile(tile, input.anim_time_sec, script_hook);
        if (!transform.visible || transform.alpha <= 0.0f) return;
        transform.tile = &tile;
        plan.transforms.push_back(transform);
    });

    // All tiles belong to the same contiguous area. Their order breaks ties without stable_sort's temporary buffer.
    std::ranges::sort(plan.transforms, [](const auto& a, const auto& b) {
        if (a.tile->layer_order != b.tile->layer_order) return a.tile->layer_order < b.tile->layer_order;
        if (a.z_bias != b.z_bias) return a.z_bias < b.z_bias;
        return a.tile < b.tile;
    });
}

[[nodiscard]] inline SpriteLayerPlacement PlaceSpriteLayer(const SpriteCompositionInput& input,
                                                           const SpriteExtensionTransform& transform) noexcept {
    const auto& tile = *transform.tile;
    const f32 base_x = static_cast<f32>(transform.offset_x) + tile.anchor.subpixel_x -
                       (tile.anchor.anchor_x * static_cast<f32>(tile.w));
    const f32 base_y = static_cast<f32>(transform.offset_y) + tile.anchor.subpixel_y -
                       (tile.anchor.anchor_y * static_cast<f32>(tile.h));
    const u32 frame_idx = sprite_ext_internal::ResolveSpriteExtAnimFrameIndex(tile.anim, input.anim_time_sec);
    SpriteLayerPlacement placement{
        .active_file = tile.SelectFrameFile(input.high_res, frame_idx),
        .frame_index = frame_idx,
        .stitched_x = sprite_ext_internal::ComputeSpriteExtStitchedAxis(
            base_x, input.parent_width, tile.w, input.parent_flip_x && tile.anchor.mirror_x_on_flip),
        .stitched_y = sprite_ext_internal::ComputeSpriteExtStitchedAxis(
            base_y, input.parent_height, tile.h, input.parent_flip_y && tile.anchor.mirror_y_on_flip),
        .flip_x = input.parent_flip_x && tile.anchor.flip_texture_with_parent,
        .flip_y = input.parent_flip_y && tile.anchor.flip_texture_with_parent,
    };
    sprite_ext_internal::ApplySpriteExtAnimUvRect(tile.anim, input.high_res, frame_idx, placement);
    return placement;
}

} // namespace modding
