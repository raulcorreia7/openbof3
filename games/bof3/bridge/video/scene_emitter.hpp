#pragma once

// Translates a completed DisplayPageBuffer + VramTextureCache into OpenBOF SDK
// MeshDraw, SpriteDraw, DrawMeta, SceneEnvironment, LocalLight, ShadowCaster,
// and CameraView submissions, with unified SpriteComposition and strict --vanilla bypass.

#include <bof3/view/scene_presentation.hpp>
#include <engine/core/scalars.hpp>

#include "games/bof3/bridge/ext/enhancement_policy.hpp"
#include "games/bof3/bridge/ext/sprite_composition.hpp"
#include "games/bof3/bridge/scene/scene_classifier.hpp"
#include "games/bof3/bridge/video/gp0_decoder.hpp"
#include "games/bof3/bridge/video/vram_texture_cache.hpp"

#include <ankerl/unordered_dense.h>
#include <array>
#include <limits>
#include <sdk/game_api.hpp>
#include <vector>

namespace bof3::bridge {

struct MovieFrameRef {
    const ::core::u8* rgba8 = nullptr;
    ::core::u32 width = 0u;
    ::core::u32 height = 0u;
    bool active = false;
};

struct EmitFrameContext {
    const psx::GPURegisters& gpu;
    DisplayPageBuffer& page;
    const FieldEnvironment& last_field_env;
    const MovieFrameRef& movie_frame;
    ::core::u32 viewport_w = 1280u;
    ::core::u32 viewport_h = 720u;
    EnhancementPolicy policy = kEnhancedPolicy;
    ::core::u64 frame_counter = 0u;
    ::core::u64& camera_cut_epoch;
    ::core::u64& warp_epoch;
    ::core::u16& last_area_id;
    SceneEnvironment& last_region;
    ::core::usize& last_primitive_count;
};

struct PageProjection;

class SceneEmitter {
public:
    static constexpr ::core::u8 kAutoPresentationPhase = 0xFFu;

    SceneEmitter();
    void SetPresentation(visuals::Presentation data) { m_presentation = std::move(data); }
    void ResetSupport() noexcept {
        m_support_rows.clear();
        m_last_support.clear();
    }

    void SetEnhancementPolicy(const EnhancementPolicy& policy) noexcept { m_policy = policy; }
    [[nodiscard]] const EnhancementPolicy& Policy() const noexcept { return m_policy; }
    void SetVisualDiagnostics(const VisualDiagnosticsConfig& cfg) noexcept {
        if (m_diag == cfg) return;
        m_diag = cfg;
        m_diag_dirty = true;
        ActiveSpriteCompositionRegistry().SetEnabled(m_policy.sprite_composition && !cfg.vanilla &&
                                                     cfg.sprite_extensions_enabled);
    }
    [[nodiscard]] const VisualDiagnosticsConfig& VisualDiagnostics() const noexcept { return m_diag; }
    void SetSpriteCompositionRegistry(const SpriteCompositionRegistry* registry) noexcept {
        m_sprite_registry = registry;
    }
    void SetPresentationPhaseOverride(::core::u8 phase_override) noexcept { m_phase_override = phase_override; }

    void FlushToEngine(const sdk::HostServiceTable& services, VramTextureCache& vram, const EmitFrameContext& ctx);

private:
    struct UiSheet {
        ::core::u64 texture;
        ::core::u32 x, y, width, height, top, bottom, cell_width, cell_height;
        std::vector<::core::u16> sources, palettes;
        std::vector<bool> occupied;
        std::vector<sdk::Float3> ink;
        [[nodiscard]] sdk::Float3 Tint(::core::u16 palette) const;
        [[nodiscard]] bool Matches(const RecordedPrim& prim, const RecordedVertex& a, const RecordedVertex& b) const;
        [[nodiscard]] sdk::Float2 Map(const RecordedVertex& vertex) const;
    };
    void LoadUi(const sdk::HostServiceTable& services);
    [[nodiscard]] const UiSheet* FindUi(const DisplayPageBuffer& page, const RecordedPrim& prim) const;
    std::vector<UiSheet> m_ui;
    bool m_ui_loaded = false;
    struct PageBatch;
    struct MeshBatchSlice {
        ::core::usize vertex_offset = 0u;
        ::core::usize vertex_count = 0u;
        ::core::usize index_offset = 0u;
        ::core::usize index_count = 0u;
        sdk::MeshDraw proto{};
        sdk::DrawMeta meta{};
    };

    void PushVisualDiagBindings(const sdk::HostServiceTable& services, const EnhancementPolicy& policy) noexcept;
    void SubmitAuraPage(const sdk::HostServiceTable& services, const DisplayPageBuffer& page, ::core::f32 wide_margin,
                        ::core::f32 vis_w, ::core::f32 base_h);
    void SubmitEnvironmentAndAux(const sdk::HostServiceTable& services, const EmitFrameContext& ctx,
                                 const EnhancementPolicy& policy, const PageProjection& view);
    void FinalizeMeshes();
    const SpriteCompositionRegistry* ActiveComposition(const EnhancementPolicy& policy) const;

    EnhancementPolicy m_policy = kEnhancedPolicy;
    visuals::Presentation m_presentation{};
    VisualDiagnosticsConfig m_diag{};
    bool m_diag_dirty = false;
    const SpriteCompositionRegistry* m_sprite_registry = nullptr;
    ::core::u8 m_phase_override = kAutoPresentationPhase;

    ankerl::unordered_dense::map<::core::u64, ::core::f32> m_owner_view_z;
    ankerl::unordered_dense::map<::core::u64, ::core::f32> m_support_view_z;
    void SubmitMovie(const sdk::HostServiceTable& services, VramTextureCache& vram, const EmitFrameContext& ctx,
                     ::core::f32 host_aspect);
    ::core::f32 OwnerDepth(::core::u64 owner, ::core::f32 depth) const;
    ::core::f32 SupportDepth(::core::u64 shadow_owner, ::core::u64 owner, ::core::f32 depth) const;
    void SubmitLists(const sdk::HostServiceTable& services, sdk::ColorRGBA clear) const;
    void BuildOwnerSupports(const VramTextureCache& vram, const EmitFrameContext& ctx, bool hd_lighting);
    void GatherSupport(const VramTextureCache& vram, const DisplayPageBuffer& page, const RecordedPrim& p);
    void SmoothSupports(::core::u64 tick);
    void SetShadowMeta(sdk::DrawMeta& meta, const RecordedPrim& prim, ::core::f32 base_hf) const;
    struct Support {
        void AddPanel(const DisplayPageBuffer& page, const RecordedPrim& p);
        // Crossed billboard panels share a vertical edge at the trunk. Outer corners extend past its base.
        std::array<sdk::Float2, 4> common{};
        ::core::u8 common_count = 0u;
        ::core::u32 faces = 0u;
        ::core::f32 row = std::numeric_limits<::core::f32>::lowest();
        ::core::f32 top = std::numeric_limits<::core::f32>::max();
        ::core::f32 clearance = 0.0f;
        ::core::f32 origin = 0.0f;
        ::core::f32 offset = 0.0f;
        ::core::u64 tick = 0u;
    };
    ankerl::unordered_dense::map<::core::u64, Support> m_support_rows;
    ankerl::unordered_dense::map<::core::u64, Support> m_last_support;
    ::core::u64 m_support_epoch = 0u;
    ResolvedSpriteComposition m_resolved_comp{};

    std::vector<sdk::MeshVertex> m_flush_vertices;
    std::vector<::core::u32> m_flush_indices;
    std::vector<MeshBatchSlice> m_flush_slices;
    std::vector<sdk::MeshDraw> m_flush_meshes;
    std::vector<sdk::DrawMeta> m_flush_meta;
    std::vector<sdk::SpriteDraw> m_flush_sprites;
    std::vector<sdk::LocalLight> m_flush_lights;
    std::vector<sdk::ShadowCaster> m_flush_casters;
    std::vector<sdk::VfxCue> m_flush_cues;
    ::core::u64 m_last_spell_cue_frame = 0u;
    ::core::u16 m_last_spell_cue_ability = 0u;
};

} // namespace bof3::bridge
