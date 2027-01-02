#pragma once

// PSX GPU ordering-table bucket, world-end, clip, and primitive ownership hooks
// wired into games/bof3/runtime/gpu so VideoBridge classifies world vs overlay
// passes, camera weather motion, and battle combatant visual anchors.

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include "games/bof3/bridge/scene/aura_catalog.hpp"
#include "gpu/scene.h"
#include "gpu/video.h"

#include <array>
#include <sdk/game_api.hpp>
#include <vector>

namespace bof3::bridge {

using ::core::f32;
using ::core::i16;
using ::core::i32;
using ::core::u32;
using ::core::u8;

struct BattleAuraAnchor {
    u32 owner_key = 0u;
    u32 stable_identity = 0u;
    i16 screen_x = 0;
    i16 screen_y = 0;
    f32 view_z = 0.0f;
    u32 rgb24 = 0u;
    f32 intensity = 0.0f;
    f32 secondary_strength = 0.0f;
    u8 kind = 0u;
    u8 is_enemy = 0u;
    u8 slot = 0u;
    TailoredAuraBuildInput pose{};
};

// The video decoder and the document UI refer to the same ordered scene records.
// Projection ownership lasts only for the current presentation of this page.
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
    // Presentation only. GP0 coordinates and snapshot data stay in the original pixel grid.
    ::core::f32 sub_x = 0.0f;
    ::core::f32 sub_y = 0.0f;
};

struct ShadowInk {
    ::core::f32 left, right, top, bottom;
    psx::HiddenSlots slots;
};

struct RecordedSpriteMeta {
    psx::SpriteState state{};
    ::core::i16 anchor_x = 0;
    ::core::i16 anchor_y = 0;
    ::core::u16 pose = 0u;
    ::core::f32 motion_x = 0.0f;
    ShadowInk ink{};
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

    // Presentation-only ownership for a partial document. Keep primitive indices in draw order.
    std::vector<::core::usize> projected_ui;
    ::core::u32 projected_ui_mask = 0u;

    void ClearUIProjection() noexcept {
        projected_ui.clear();
        projected_ui_mask = 0u;
    }

    void Clear() noexcept {
        ClearUIProjection();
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

[[nodiscard]] ::core::Span<const BattleAuraAnchor> CurrentBattleAuraAnchors() noexcept;
[[nodiscard]] bool HasRecentFieldOwners() noexcept;
[[nodiscard]] bool HasScriptedFieldCamera(::core::u16 area_id) noexcept;
[[nodiscard]] f32 CurrentFieldCameraPitchRad() noexcept;

void InstallFieldSceneHooks() noexcept;
void ResetFieldSceneCaches() noexcept;

// HookSystem lifecycle callbacks wired in DecompGameHost::Init.
[[nodiscard]] i32 FieldSceneViewportLeft() noexcept;
[[nodiscard]] i32 FieldSceneViewportRight() noexcept;
[[nodiscard]] i32 FieldSceneRingInset(i32 inset) noexcept;
[[nodiscard]] i32 FieldSceneWorldMapCloudDepth(i32 otz, i32 cue) noexcept;
void FieldSceneFixedEnemyCard(i32* x, i32* y) noexcept;
[[nodiscard]] i32 FieldSceneWrapPartyPanel(i16* x, i16* y, i16* last_x, i16* last_y) noexcept;
void FieldSceneBeginDecal(const void* cell, u32 scroll, u32 drift);
void FieldSceneBeginModel(const void* owner);
void FieldSceneBeginSprite(const void* actor);
void FieldSceneEndDraw();
void FieldSceneUIPanelBegin();
void FieldSceneUIPanelEnd();

} // namespace bof3::bridge
