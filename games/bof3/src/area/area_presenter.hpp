#pragma once

#include <bof3/content.hpp>
#include <bof3/field_story.hpp>
#include <bof3/types.hpp>
#include <bof3/world.hpp>
#include <openbof/contract.hpp>

#include "camera/orbit_camera.hpp"

#include <ankerl/unordered_dense.h>
#include <vector>

namespace bof3 {

using namespace core;

struct PresentOptions {
    u64 content_revision = 1u;
    f64 sim_seconds = 0.0;
    u32 sprite_sheet_columns = 1u;
    bool interior = false;
    bool allow_widescreen = true;
    u8 weather_kind = 0u;
    f32 weather_intensity = 0.0f;
    f32 time_of_day = 12.0f;
};

struct PresentStats {
    usize mesh_count = 0u;
    usize terrain_quads = 0u;
    usize model_quads = 0u;
    usize sprite_count = 0u;
    u32 active_animations = 0u;
    u64 textures_uploaded = 0u;
    u64 cache_hits = 0u;
};

// Uploads area atlas/model/sprite textures with revision caching, emits terrain and
// AreaModel MeshDraws respecting cell patches, 30 Hz tile animations, and tile_blend,
// submits depth-sorted 3D camera-facing billboard SpriteDraws, and updates openbof::SceneEnvironment.
class AreaPresenter {
public:
    void ClearCache() noexcept;

    PresentStats Present(const openbof::HostServiceTable* services, const sim::SimWorld& world,
                         const GameContent* content, const FieldMap& area, u32 area_index, const OrbitCamera& camera,
                         const FieldStory& story, const PresentOptions& options = {});

    [[nodiscard]] usize CachedTextureCount() const noexcept { return m_tex_cache.size(); }

private:
    struct TextureStamp {
        uptr data_ptr = 0u;
        usize byte_count = 0u;
        u32 width = 0u;
        u32 height = 0u;
        u64 revision = 0u;
    };

    struct MeshBatch {
        u64 texture_id = 0u;
        u32 layer = 1u;
        u8 blend = openbof::kBlendAlpha;
        bool depth_write = true;
        std::vector<openbof::MeshVertex> vertices;
        std::vector<u32> indices;
    };

    struct SortedSprite {
        f32 depth = 0.0f;
        openbof::SpriteDraw sprite{};
    };

    bool UploadRawCached(const openbof::HostServiceTable* services, u64 tex_id, u32 width, u32 height, ByteSpan bytes,
                         u64 revision, PresentStats& stats);
    bool UploadImageCached(const openbof::HostServiceTable* services, u64 tex_id, const sim::RenderImage& img,
                           u64 revision, PresentStats& stats);
    void UploadTextures(const openbof::HostServiceTable* services, const GameContent* content, const FieldMap& area,
                        u32 area_index, u64 revision, PresentStats& stats);
    MeshBatch& AcquireBatch(u64 texture_id, u32 layer, u8 blend, bool depth_write);
    void BuildTerrainAndWalls(const FieldMap& area, const FieldStory& story, u64 atlas_tex_id, f64 sim_seconds,
                              PresentStats& stats);
    void BuildAreaModels(const FieldMap& area, const FieldStory& story, u32 area_index, PresentStats& stats);
    void BuildBillboards(const sim::SimWorld& world, const FieldMap& area, const OrbitCamera& camera,
                         const PresentOptions& options, PresentStats& stats);
    static void EmitEnvironment(const openbof::HostServiceTable* services, const FieldMap& area,
                                const PresentOptions& options);

    ankerl::unordered_dense::map<u64, TextureStamp> m_tex_cache{};
    std::vector<u32> m_slot_remap{};
    std::vector<u16> m_patched_grid{};
    std::vector<std::array<f32, kQuadCornerCount>> m_patched_heights{};
    std::vector<MeshBatch> m_batches{};
    std::vector<openbof::MeshDraw> m_meshes{};
    std::vector<SortedSprite> m_sorted_sprites{};
    std::vector<openbof::SpriteDraw> m_sprites{};
};

} // namespace bof3
