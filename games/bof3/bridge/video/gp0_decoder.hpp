#pragma once

// GP0 primitive/rect/line decoder, mirrored-UV unwrapping, widescreen guard
// configuration, and double-buffered display-page primitive recording.

#include <engine/core/scalars.hpp>

#include "games/bof3/bridge/scene/scene_hooks.hpp"
#include "gpu/scene.h"
#include "gpu/video.h"

#include <array>
#include <sdk/game_api.hpp>
#include <vector>

namespace bof3::bridge {

class VramTextureCache;

struct RecordedVertex {
    ::core::f32 x = 0.0f;
    ::core::f32 y = 0.0f;
    ::core::f32 view_z = 0.0f;
    ::core::f32 u = 0.0f;
    ::core::f32 v = 0.0f;
    ::core::u8 r = 128u;
    ::core::u8 g = 128u;
    ::core::u8 b = 128u;
    ::core::u8 pad = 0u;
};

struct RecordedSpriteMeta {
    psx::SpriteState state{};
    ::core::i16 anchor_x = 0;
    ::core::i16 anchor_y = 0;
    ::core::u16 pose = 0u;
};

struct RecordedPrim {
    ::core::u32 first_vertex = 0u;
    ::core::u32 sprite_meta_idx = 0xFFFFFFFFu;
    ::core::u8 vertex_count = 0u; // 3 = tri, 4 = quad (Z-order 0,1,2 / 2,1,3)
    bool textured = false;
    bool semi = false;
    bool raw_tex = false;
    ::core::u16 tpage = 0u;
    ::core::u16 clut = 0u;
    ::core::u32 twin = psx::GPURegisters::kDefaultWindow;
    ::core::i16 clip_x0 = 0;
    ::core::i16 clip_y0 = 0;
    ::core::i16 clip_x1 = 319;
    ::core::i16 clip_y1 = 239;
    bool viewport_clip = false;
    bool is_scrolling_decal = false;
    psx::DrawBucket bucket = psx::DrawBucket::Unknown;
    psx::SceneLayer scene_layer = psx::SceneLayer::Inactive;
    ::core::u64 owner_name = 0u;
    ::core::f32 support_y = 0.0f;
    ::core::f32 anchor_row = 0.0f;
    ::core::f32 clearance = 0.0f;
    ::core::u64 shadow_root = 0u;
    ::core::u8 battle_role = 0u;
    bool owner_anchored = false;
    bool owner_raised = false;
    bool owner_sprite = false;
    psx::HiddenSlots painted_shadow{};
};

struct DisplayPageBuffer {
    std::vector<RecordedVertex> vertices;
    std::vector<RecordedPrim> prims;
    std::vector<RecordedSpriteMeta> sprite_metas;
    FieldEnvironment field_env{};
    std::array<BattleAuraAnchor, kSceneMaxBattleCombatants> aura_anchors{};
    ::core::usize aura_count = 0u;
    sdk::ColorRGBA clear_color{0.0f, 0.0f, 0.0f, 1.0f};
    ::core::i32 origin_y = 0;
    bool has_field_env = false;
    bool has_direct_vram_bg = false;
    bool started_this_frame = false;
    bool dirty_since_present = false;

    void Clear() noexcept {
        vertices.clear();
        prims.clear();
        sprite_metas.clear();
        has_field_env = false;
        aura_count = 0u;
        has_direct_vram_bg = false;
        started_this_frame = false;
        dirty_since_present = false;
        clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    }
};

struct Gp0DecodeContext {
    psx::GPURegisters& gpu;
    VramTextureCache& vram;
    std::array<DisplayPageBuffer, 2u>& pages;
    ::core::i32& last_drawn_page;
    ::core::u8& restored_hold_frames;
    psx::SceneLayer scene_layer = psx::SceneLayer::Inactive;
    psx::DrawBucket draw_bucket = psx::DrawBucket::Unknown;
    bool viewport_clip = false;
};

class Gp0Decoder {
public:
    Gp0Decoder() { m_line_scratch.reserve(64u); }

    [[nodiscard]] static ::core::i32 ActiveDrawPageIndex(const psx::GPURegisters& gpu) noexcept {
        if (gpu.disp_h > psx::GPURegisters::kDefaultHeight) return 0;
        return gpu.area_start_y >= psx::GPURegisters::kDefaultHeight ? 1 : 0;
    }

    [[nodiscard]] static bool IsOffscreenDrawTarget(const psx::GPURegisters& gpu) noexcept {
        const ::core::i32 base_w = gpu.disp_w > 0 ? gpu.disp_w : psx::kRetailViewportWidth;
        return gpu.area_start_x >= base_w || gpu.area_start_y >= 2 * psx::GPURegisters::kDefaultHeight ||
               gpu.area_end_x < gpu.area_start_x || gpu.area_end_y < gpu.area_start_y;
    }

    static void ConfigureWidescreen(::core::u32 viewport_w, ::core::u32 viewport_h, bool vanilla,
                                    bool wide_boss_framing = true) noexcept;

    ::core::i32 PushPrim(Gp0DecodeContext& ctx, const ::core::u32* packets, ::core::i32 max_len);

private:
    struct LinePoint {
        ::core::i16 x = 0;
        ::core::i16 y = 0;
        ::core::u32 color = 0u;
    };

    static void PreparePageForDraw(Gp0DecodeContext& ctx, ::core::i32 page_idx) noexcept;
    static void PopulatePrimOwnerMeta(const Gp0DecodeContext& ctx, DisplayPageBuffer& page, RecordedPrim& prim,
                                      const psx::PrimitiveOwner& owner) noexcept;

    ::core::i32 DecodePolygon(Gp0DecodeContext& ctx, const ::core::u32* packets, ::core::i32 max_len, ::core::u8 code);
    ::core::i32 DecodeRect(Gp0DecodeContext& ctx, const ::core::u32* packets, ::core::i32 max_len, ::core::u8 code);
    ::core::i32 DecodeLine(Gp0DecodeContext& ctx, const ::core::u32* packets, ::core::i32 max_len, ::core::u8 code);
    void EmitLineQuad(const Gp0DecodeContext& ctx, ::core::f32 x0, ::core::f32 y0, ::core::f32 x1, ::core::f32 y1,
                      ::core::u32 c0, ::core::u32 c1, bool semi, ::core::i32 page_idx);

    std::vector<LinePoint> m_line_scratch;
};

} // namespace bof3::bridge
