#pragma once

// Generic data-driven Sprite Composition & Override registry (media/sprite_extensions/<pack>/extensions.json).
// Backwards-compatible with schema 1 and supports schema 2 composition ops (attach, replace, suppress),
// multi-frame animation, flip-aware sub-pixel stitched anchoring, explicit Z-order layering, and
// lighting/shadow/palette/PBR material inheritance.

#include <engine/core/memory/string_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <ankerl/unordered_dense.h>
#include <functional>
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

[[nodiscard]] Expected<SpriteExtensionPack, Str> ParseSpriteExtensionsJson(StrView pack_name, StrView json_text);

class SpriteExtensionRegistry {
public:
    Expected<usize, Str> LoadFromVfs(const io::Vfs& vfs);
    void RegisterPack(SpriteExtensionPack pack);

    [[nodiscard]] std::vector<const SpriteExtensionTile*>
    QueryActiveTiles(u32 area_id, SpriteJointBox parent_joint, Span<const SpriteJointBox> present_joints) const;

    [[nodiscard]] std::vector<SpriteExtensionTransform>
    ResolveActiveTransforms(u32 area_id, SpriteJointBox parent_joint, Span<const SpriteJointBox> present_joints,
                            f64 anim_time_sec, const SpriteExtensionScriptHook& script_hook = {}) const;

    [[nodiscard]] SpriteCompositionResult ResolveComposition(const SpriteCompositionInput& input,
                                                             const SpriteExtensionScriptHook& script_hook = {}) const;

    [[nodiscard]] usize PackCount() const noexcept { return m_pack_count; }

private:
    struct AreaEntries {
        std::vector<SpriteExtensionTile> tiles;
        StringMap<usize> index_by_id;
    };

    ankerl::unordered_dense::map<u32, AreaEntries> m_areas;
    usize m_pack_count = 0u;
};

} // namespace modding
