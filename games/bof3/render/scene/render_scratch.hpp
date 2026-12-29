#pragma once

// Render scratch buffers, retained field mesh cache, UI/area presenters, and cross-TU render helpers.
// Included only by scene render/content/host TUs that touch GPU batching or presenters.

#include <bof3/render/scene/area_presenter.hpp>
#include <bof3/render/ui/bitmap_font.hpp>
#include <bof3/render/ui/retail_ui_presenter.hpp>
#include <bof3/render/ui/window_chrome.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>
#include <bof3/systems/field/camp_scene.hpp>

#include "scene_types.hpp"

#include <ankerl/unordered_dense.h>
#include <array>
#include <limits>
#include <sdk/contract.hpp>
#include <vector>

namespace bof3 {
struct FieldMap;
struct FieldStory;
struct GameContent;
} // namespace bof3

namespace bof3::core {
class Flags;
using FlagBank = Flags;
} // namespace bof3::core

namespace bof3::party {
struct PartyRoster;
} // namespace bof3::party

namespace sim {
struct RenderImage;
} // namespace sim

namespace bof3::scene {

struct BattleScene;
struct FieldScene;

struct BatchKey {
    u64 texture_id = 0u;
    u32 layer = 1u;
    u8 blend = sdk::kBlendAlpha;
    bool depth_write = true;

    [[nodiscard]] bool operator==(const BatchKey&) const noexcept = default;
};

struct BatchKeyHash {
    [[nodiscard]] usize operator()(const BatchKey& k) const noexcept {
        constexpr u64 kMix = 0x9e3779b97f4a7c15ULL;
        u64 h = ankerl::unordered_dense::hash<u64>{}(k.texture_id);
        const u64 packed = (u64{k.layer} << 16u) | (u64{k.blend} << 8u) | (k.depth_write ? 1u : 0u);
        h ^= packed + kMix + (h << 6u) + (h >> 2u);
        return static_cast<usize>(h);
    }
};

struct MeshBatch {
    u64 texture_id = 0u;
    u32 layer = 1u;
    u8 blend = sdk::kBlendAlpha;
    bool depth_write = true;
    std::vector<sdk::MeshVertex> vertices{};
    std::vector<u32> indices{};
};

struct RetainedFieldCache {
    const void* services_host = nullptr;
    const FieldMap* area_ptr = nullptr;
    u32 area_index = std::numeric_limits<u32>::max();
    u64 patch_sig = 0u;
    u64 model_sig = 0u;
    std::vector<u8> is_animated_slot{};
    std::vector<u32> animated_cell_indices{};
    std::vector<u32> animated_geom_indices{};
    std::vector<u16> patched_grid{};
    std::vector<std::array<f32, kQuadCornerCount>> patched_heights{};
    std::vector<u64> mesh_handles{};
    std::vector<sdk::RetainedMeshDraw> draws{};
    usize static_geometry_count = 0u;
    usize static_model_count = 0u;
    bool valid = false;
};

struct AnimatedTerrainCache {
    const FieldMap* area_ptr = nullptr;
    u32 area_index = std::numeric_limits<u32>::max();
    u64 patch_sig = 0u;
    u64 anim_gate_sig = 0u;
    u32 last_anim_tick = std::numeric_limits<u32>::max();
    bool valid = false;
    std::vector<u32> last_slot_remap{};
    std::vector<MeshBatch> batches{};
    std::vector<sdk::MeshDraw> draws{};
    usize geom_count = 0u;

    void Clear() noexcept {
        area_ptr = nullptr;
        area_index = std::numeric_limits<u32>::max();
        patch_sig = 0u;
        anim_gate_sig = 0u;
        last_anim_tick = std::numeric_limits<u32>::max();
        valid = false;
        last_slot_remap.clear();
        batches.clear();
        draws.clear();
        geom_count = 0u;
    }
};

struct RenderScratch {
    ankerl::unordered_dense::map<u64, u64> uploaded_stamps{};
    const void* uploaded_services_host = nullptr;
    const FieldMap* uploaded_area_ptr = nullptr;
    u32 uploaded_area_index = std::numeric_limits<u32>::max();
    const GameContent* uploaded_content_ptr = nullptr;
    usize uploaded_sprites_size = 0u;
    ui::ChromeDrawBuffer chrome{};
    std::vector<sdk::Quad2D> quads{};
    std::vector<sdk::Triangle2D> tris{};
    std::vector<sdk::Label2D> labels{};
    std::vector<sdk::SpriteDraw> sprites{};
    std::vector<sdk::DrawMeta> draw_meta{};
    std::vector<MeshBatch> batches{};
    ankerl::unordered_dense::map<BatchKey, usize, BatchKeyHash> batch_lookup{};
    usize last_batch_idx = 0u;
    usize active_batch_count = 0u;
    std::vector<sdk::MeshDraw> meshes{};
    std::vector<u32> slot_remap{};
    std::vector<u16> patched_grid{};
    std::vector<std::array<f32, kQuadCornerCount>> patched_heights{};
    RetainedFieldCache retained{};
    AnimatedTerrainCache anim_cache{};
    menu::CampRenderBatch camp_batch{};
    story::PsxPrimEmitter emitter{};
    std::vector<sdk::MeshVertex> emitter_verts{};
    std::vector<u32> emitter_indices{};
    std::vector<sdk::MeshDraw> emitter_draws{};
    ui::UiDrawBatch ui_batch{};
    usize last_geometry_count = 0u;
    usize last_model_count = 0u;

    void PreReserve();
    void ResetBatches() noexcept;
    void ClearTextureCache() noexcept;
    void ReleaseRetainedMeshes(const sdk::HostServiceTable* services) noexcept;
    MeshBatch& AcquireBatch(u64 texture_id, u32 layer, u8 blend, bool depth_write);
};

struct SceneRenderSubHost {
    ui::BitmapFontMetrics font_metrics{};
    field::AreaPresenter area_presenter{};
    ui::RetailUiPresenter ui_presenter{};
    RenderScratch scratch{};
};

[[nodiscard]] sdk::ColorRGBA ClampSafeColor(Vec4 c) noexcept;
[[nodiscard]] sdk::Float2 ComputeSpriteWorldSize(const sim::RenderImage* img, f32 fallback_w, f32 fallback_h) noexcept;
void UploadRawCached(const sdk::HostServiceTable* services, ankerl::unordered_dense::map<u64, u64>& cache, u64 tex_id,
                     u32 w, u32 h, ByteSpan bytes, u64 explicit_stamp = 0u);
void UploadEnemyImageCached(const sdk::HostServiceTable* services, ankerl::unordered_dense::map<u64, u64>& cache,
                            u64 tex_id, const sim::RenderImage& img);
void Submit2DAndSprites(const sdk::HostServiceTable* services, RenderScratch& scratch, const ScreenFade& fade);
void SubmitUiBatchWithFade(const sdk::HostServiceTable* services, ui::UiDrawBatch& batch, const ScreenFade& fade,
                           RenderScratch& scratch);
void FlushEmitterAndSubmitMeshes(const sdk::HostServiceTable* services, story::PsxPrimEmitter& emitter,
                                 RenderScratch& scratch);
void ClearWorldDrawState(const sdk::HostServiceTable* services);
void ApplyCameraAndEnvironment(const sdk::HostServiceTable* services, Vec3 target, sdk::ColorRGBA clear_color,
                               u8 presentation_phase = 0u) noexcept;
void MergeUiBatch(const ui::UiDrawBatch& batch, RenderScratch& scratch);
void RenderBattleOverlayWindows(const BattleScene& battle, const GameContent* content,
                                const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, ui::WindowSkin skin,
                                u32 viewport_w, u32 viewport_h);
void UploadAreaTextures(const sdk::HostServiceTable* services, const GameContent* content, const FieldMap& area,
                        u32 area_index, RenderScratch& scratch);
void BuildFieldSprites(const sdk::HostServiceTable* services, const GameContent* content,
                       const party::PartyRoster& roster, const FieldMap& area, u32 area_index, const FieldStory& story,
                       const bof3::core::FlagBank& flags, const FieldScene* field_scene, bool hide_field_actors,
                       u32 anim_tick, f32 alpha, RenderScratch& scratch);

} // namespace bof3::scene
