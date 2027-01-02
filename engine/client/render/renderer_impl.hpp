#pragma once

#include <engine/client/render/frame_graph.hpp>
#include <engine/client/render/frame_pacer.hpp>
#include <engine/client/render/hd2d_post.hpp>
#include <engine/client/render/organic_aura.hpp>
#include <engine/client/render/visual_fx.hpp>
#include <engine/modding/sprite_extensions.hpp>
#include <engine/rhi/shader_compiler.hpp>

#include "renderer_internal.hpp"
#include "renderer_shader_sources.hpp"

#include <array>
#include <vector>

namespace client {

struct LightAoUniforms;

namespace internal {

struct BatchDrawMeta {
    u8 actor_mode = 0u;
    u32 shadow_surface = 0u;
    bool is_occluder = false;
    bool is_water = false;
    bool no_bloom = false;
    u8 battle_side = 0u;
    u64 normal_tex_id = 0u;
    u64 orm_tex_id = 0u;
    u64 emissive_tex_id = 0u;
};

struct ShadowBounds {
    Vec3 low{};
    Vec3 high{};
    explicit ShadowBounds(Span<const Vertex> vertices) noexcept;
};

struct DrawMetaIndex {
    ankerl::unordered_dense::map<u64, const contract::DrawMeta*> by_id{};
    ankerl::unordered_dense::set<u64> claimed_non_sprite_ids{};
    std::vector<const contract::DrawMeta*> dynamic_mesh_metas{};
    std::vector<const contract::DrawMeta*> sprite_only_metas{};
};

struct ResolvedSpriteMeta {
    BatchDrawMeta meta{};
    SpriteShadow shadow{};
    bool preserve_receiver = false;
};

} // namespace internal

struct Renderer::Impl {
    internal::Device device;
    void* window = nullptr;
    std::array<internal::PipelineHandle, internal::kScenePipelineCount> pipelines{};
    std::array<internal::PipelineHandle, internal::kScenePipelineCount> mask_pipelines{};
    std::array<internal::PipelineHandle, internal::kUiPipelineCount> ui_pipelines{};
    std::array<internal::PipelineHandle, internal::kUiPipelineCount> ui_mask_pipelines{};
    std::array<internal::PipelineHandle, internal::kScenePipelineCount> hd_pipelines{};
    std::array<internal::PipelineHandle, internal::kScenePipelineCount> hd_mask_pipelines{};
    std::array<internal::PipelineHandle, internal::kScenePipelineCount> world_pipelines{};
    std::array<internal::PipelineHandle, internal::kScenePipelineCount> world_hd_pipelines{};
    std::array<internal::PipelineHandle, internal::kScenePipelineCount> world_precise_pipelines{};
    std::array<internal::PipelineHandle, internal::kScenePipelineCount> world_hd_precise_pipelines{};
    internal::WorldShaderBlobs world_shaders{};
    internal::WorldShaderBlobs world_precise_shaders{};
    internal::MaskShaderBlobs mask_shaders{};
    internal::PipelineHandle present_pipeline{};
    internal::PipelineHandle present_target_pipeline{};
    internal::PipelineHandle rc_compute_pso{};
    internal::PipelineHandle ao_shadow_pso{};
    internal::PipelineHandle shadow_cast_pso{};
    internal::PipelineHandle shadow_atlas_pso{};
    internal::PipelineHandle shadow_atlas_r32_pso{};
    internal::PipelineHandle bloom_extract_pso{};
    internal::PipelineHandle bloom_blur_pso{};
    internal::PipelineHandle composite_pso{};
    internal::PipelineHandle composite_aura_pso{};
    internal::PipelineHandle aura_seed_bg_pso{};
    internal::PipelineHandle aura_seed_actor_pso{};
    internal::PipelineHandle aura_field_pso{};
    internal::PipelineHandle aura_resolve_pso{};
    internal::SamplerHandle linear{};
    internal::SamplerHandle nearest{};
    internal::SamplerHandle linear_repeat{};
    internal::SamplerHandle nearest_repeat{};
    internal::SamplerHandle shadow_compare_sampler{};
    internal::Texture offscreen;
    internal::TextureHandle scene_color{};
    internal::TextureHandle depth{};
    internal::TextureHandle hdr_color{};
    internal::TextureHandle hdr_lit{};
    internal::TextureHandle scene_receiver{};
    internal::TextureHandle shadow_mask{};
    internal::TextureHandle shadow_atlas{};
    internal::TextureHandle shadow_atlas_depth{};
    internal::u32 shadow_atlas_size = 0u;
    bool shadow_atlas_is_depth = true;
    gfx::ShadowCascadeHostUniforms shadow_cascade_ubo{};
    bool shadow_atlas_has_casters = false;
    bool enable_csm = false;
    internal::DrawMetaIndex meta_idx;
    std::vector<internal::Batch> split_world_batches;
    std::vector<internal::u32> sorted_indices;
    std::vector<internal::ResolvedSpriteMeta> sorted_sprite_meta;
    internal::u64 logged_shadow_cascade_state = ~internal::u64{0};
    struct ShadowAtlasCasterDraw {
        internal::BufferHandle vb{};
        internal::BufferHandle ib{};
        internal::TextureHandle tex{};
        internal::u32 start = 0u;
        internal::u32 count = 0u;
        internal::ModelMatrix4 model{};
        f32 alpha_cutout = 0.0f;
        bool has_indices = false;
    };
    std::vector<ShadowAtlasCasterDraw> shadow_atlas_casters;
    struct ShadowCasterRange {
        internal::u64 vertices;
        internal::u64 indices;
        internal::u32 count;
        internal::ShadowBounds bounds;
    };
    std::vector<ShadowCasterRange> shadow_caster_ranges;
    std::vector<internal::Vertex> shadow_caster_verts;
    bool shadow_caster_vb_dirty = false;
    internal::BufferHandle shadow_caster_vb{};
    internal::usize shadow_caster_vb_capacity = 0u;
    struct ShadowDraw {
        internal::Batch batch;
        internal::u64 owner;
        internal::Vec4 projection;
        internal::Vec4 opacity;
    };
    std::vector<ShadowDraw> shadow_draws;
    struct AuraSeedDraw {
        internal::Batch batch;
        internal::u32 owner_key = 0u;
        internal::u32 row = 0u;
        f32 support_y_norm = 0.0f;
    };
    std::vector<AuraSeedDraw> aura_seed_draws;
    std::vector<aura::DecodedAuraCue> aura_frame_cues;
    aura::AuraPresentationTracker aura_tracker{};
    internal::UVec2 aura_logical_extent{320u, 240u};
    bool legacy_contacts = false;
    bool project_shadows = false;
    struct ShadowRoot {
        f32 left = std::numeric_limits<f32>::max();
        f32 right = std::numeric_limits<f32>::lowest();
        f32 nearest_depth = 1.0f;
        CharacterShadowProjection light{};
        bool solved = false;
        bool world_space = false;
    };
    ankerl::unordered_dense::map<internal::u64, ShadowRoot> shadow_roots;
    bool RenderShadowMask(internal::CommandListHandle cmd, internal::UVec2 extent);
    bool EnsureShadowAtlas(internal::u32 resolution);
    bool RenderShadowAtlasPass(internal::CommandListHandle cmd);
    FGResourceHandle ScheduleShadowAtlas(bool* ok_ptr);
    internal::TextureHandle rc_c0{};
    internal::TextureHandle rc_c1{};
    internal::TextureHandle black_tex{};
    internal::TextureHandle particle_atlas_tex{};
    internal::UVec2 scene_color_size{};
    internal::TextureFormat scene_color_format = internal::TextureFormat::RGBA8Unorm;
    internal::UVec2 depth_size{};
    internal::TextureFormat depth_format = internal::TextureFormat::D32Float;
    internal::UVec2 hdr_size{};
    internal::UVec2 rc_grid_size{};
    internal::UVec2 hdr_failed_extent{};
    bool hd_pipelines_ready = false;
    internal::GlyphAtlas atlas;
    internal::Scene scene;
    std::vector<internal::Texture> images;
    struct GpuRetainedMesh {
        internal::ShadowBounds bounds;
        internal::BufferHandle vb{};
        internal::BufferHandle ib{};
        internal::u32 vertex_count = 0u;
        internal::u32 index_count = 0u;
        internal::u64 texture_id = 0u;
        internal::u64 brightmap_id = 0u;
        internal::PaletteBinding palette{};
        internal::i32 layer = 1;
        sim::BlendMode blend = sim::BlendMode::Alpha;
        bool depth_test = true;
        bool depth_write = true;
        bool flash = false;
        bool has_indices = false;
    };
    internal::WorldTextureMap world_textures;
    internal::WorldTextureMap sprite_ext_stash;
    std::vector<internal::u64> sprite_ext_texture_ids;
    internal::u64 sprite_ext_tex_revision = 0u;
    ankerl::unordered_dense::map<internal::u64, GpuRetainedMesh> retained_gpu_meshes;
    std::vector<internal::Vertex> retained_upload_verts;
    internal::WorldCameraBasis active_world_cam{};
    bool has_world_cam = false;
    bool particle_pan_applied = false;
    internal::Opt<internal::Vec3> last_weather_motion{};
    internal::BufferHandle buffer{};
    internal::usize capacity = 0;
    internal::BufferHandle present_vb{};
    internal::BufferHandle quad_buffer{};
    internal::usize quad_capacity_bytes = 0;
    internal::BufferHandle quad_index_buffer{};
    internal::usize quad_index_capacity_quads = 0;
    internal::BufferHandle static_buffer{};
    internal::usize static_capacity = 0;
    Hd2dPostConfig raw_post_config{};
    Hd2dPostConfig post_config{};
    DisplayConfig display_config{};
    mutable ViewportPlanCache viewport_cache{};
    sim::SceneEnvironment active_env{};
    bool hd_post_active = false;
    PresentationFilter filter = PresentationFilter::Nearest;
    internal::TextureFormat swapchain_format = internal::TextureFormat::RGBA8Unorm;
    internal::TextureFormat hdr_format = internal::TextureFormat::RGBA16Float;
    internal::Str shader_dir;
    rhi::ShaderCache shader_cache;
    core::JobSystem* jobs = nullptr;
    internal::u64 shader_reload_count = 0;
    internal::Str last_shader_error;
    rhi::DeviceCapabilities caps{};
    bool anisotropy_enabled = false;
    VisualFxSystem visual_fx{};
    WeatherParticlePool weather_particles{};
    WorldLightingState world_lighting{};
    WeatherConfig active_weather{};
    SceneContinuityController continuity{};
    ContinuitySnapshot continuity_snapshot{};
    bool continuity_active = false;
    modding::SpriteExtensionRegistry sprite_extensions{};
    modding::SpriteExtensionScriptHook sprite_extension_hook{};
    internal::u32 active_area_id = 0u;
    OcclusionRevealParams active_occlusion_reveal{};
    bool active_is_battle = false;
    internal::Vec2 active_actor_focus_uv{-1.0f, -1.0f};
    internal::u8 active_actor_focus_side = 0u;
    internal::u64 last_fx_cut_epoch = 0u;
    internal::u32 last_cue_sample = 0u;
    internal::u64 last_warp_epoch = 0u;
    internal::u8 last_presentation_phase = 0u;
    FrameGraph post_frame_graph{};
    internal::usize last_post_pass_count = 0u;
    f32 anim_time_sec = 0.0f;
    f32 compare_split_x = 0.0f;
    internal::u64 fx_epoch = 0u;
    internal::u64 scene_color_cache_key = 0u;
    internal::u64 scene_color_cache_hits = 0u;
    internal::u64 scene_color_cache_misses = 0u;
    using BatchDrawMeta = internal::BatchDrawMeta;
    void UpdateEffectsCamera(const sim::RenderFrameOutput& frame, internal::UVec2 size);
    void DispatchFrameEffects(const sim::RenderFrameOutput& frame);
    void DispatchFrameCues(const sim::RenderFrameOutput& frame);
    void BeginShadowFrame(const sim::RenderFrameOutput& frame);
    internal::SpriteShadow ResolveSpriteShadow(internal::usize idx, const contract::DrawMeta* meta,
                                               BatchDrawMeta& dm) const;
    void CollectMeshShadow(const internal::Batch& batch, const contract::DrawMeta& meta, BatchDrawMeta& dm);
    void CollectShadow(const internal::Batch& batch, const internal::SpriteShadow& shadow, bool screen_actor = false);
    void CollectAuraSeedDraw(const internal::Batch& batch, internal::u64 draw_id, f32 support_y_norm);
    void FinalizeAuraSeedDraws();
    void SolveShadows(internal::UVec2 size, f32 shadow_dt);
    FGResourceHandle ScheduleShadowMask(internal::UVec2 extent, FGResourceHandle fg_receiver, bool* ok_ptr);
    FGResourceHandle ScheduleOrganicAuraPasses(internal::UVec2 extent, FGResourceHandle fg_receiver,
                                               FGResourceHandle fg_lit_source, internal::TextureHandle lit_source_tex,
                                               bool* ok_ptr);
    ankerl::unordered_dense::map<internal::u32, BatchDrawMeta> batch_draw_meta{};
    internal::u64 draw_meta_hash = 0u;
    bool has_draw_meta = false;
    bool scene_color_cache_valid = false;
    bool scene_color_cache_hdr = false;
    bool scene_color_cache_bloom = false;
    bool frame_owned_local_lights = false;
    bool frame_owned_shadow_casters = false;

    struct PipelineQuery {
        sim::BlendMode blend = sim::BlendMode::Alpha;
        bool depth_test = false;
        bool depth_write = false;
        bool solid_flash = false;
        bool hdr = false;
        bool alpha_mask = false;
        bool depthless_ui = false;
    };

    struct BatchPipeline {
        internal::PipelineHandle handle{};
        bool preserve_receiver = false;
    };

    struct BatchUniformKey {
        internal::u32 receiver_flags{};
        internal::u8 actor_mode{};
        bool brightmap{};
        internal::NormalEncoding normal{};
        bool orm{};
        bool emissive{};

        bool operator==(const BatchUniformKey&) const = default;
    };

    struct DrawBatchState {
        internal::PipelineHandle bound_pipeline{};
        internal::BufferHandle bound_index_buffer{};
        bool custom_viewport = false;
        bool custom_scissor = false;
        internal::Opt<BatchUniformKey> uniforms;
    };

    struct DrawBatchArgs {
        DisplayRectPx present_dst{};
        internal::Viewport full_viewport{};
        internal::ScissorRect full_scissor{};
        bool hdr = false;
        bool depthless_ui = false;
    };

    struct BatchRangeDesc {
        internal::UVec2 extent{};
        DisplayRectPx present_dst{};
        bool hdr = false;
        bool only_world = false;
        bool only_ui = false;
        bool depthless_ui = false;
    };

    ~Impl();

    void InvalidateSceneColorCache() noexcept { scene_color_cache_valid = false; }
    void RetireHdrTargets() noexcept;
    void RetireOffscreenTargets() noexcept;
    bool RebuildPipelines(internal::TextureFormat next_format, internal::StrView next_shader_dir,
                          internal::cstr fail_msg);
    bool RebuildSwapchainFormatResources(internal::TextureFormat next_format);
    bool EnsureSceneColor(internal::UVec2 extent);
    bool EnsureDepth(internal::UVec2 extent);
    bool EnsureHdrTargets(internal::UVec2 extent);
    bool EnsureBlackTexture();
    bool EnsurePresentVertexBuffer();
    bool SyncImages(internal::Span<const sim::RenderImage> frame_images);
    bool UploadVertexBuffer(internal::BufferHandle& target_buffer, internal::usize& target_capacity,
                            internal::Span<const internal::Vertex> verts, internal::cstr debug_name);
    bool EnsureQuadIndexBuffer(internal::usize required_quads);
    void DestroyRetainedMeshBuffers() noexcept;
    void DrainRetiredMeshes(sim::HostBridge& bridge) noexcept;
    bool UploadRetainedMesh(internal::u64 handle, const sim::SceneMesh& mesh);
    bool SyncRetainedMeshes(const sim::RenderFrameOutput& frame, const sim::HostBridge* retained_bridge);
    void AppendRetainedMeshes(const sim::RenderFrameOutput& frame);
    bool UploadVramAndClutPages(const sim::RenderFrameOutput& frame, const sim::HostBridge* retained_bridge);
    void UploadMaterialAndLightUniforms(const sim::RenderFrameOutput& frame, internal::UVec2 size);
    void BuildSortedSpriteMetaList(const sim::RenderFrameOutput& frame);
    void EmitSplitSpriteBatchRuns(const internal::Batch& src_batch, internal::usize sprite_verts_start,
                                  internal::Span<const internal::ResolvedSpriteMeta> sorted_meta,
                                  std::vector<internal::Batch>& out_batches);
    [[nodiscard]] internal::u32 SyncShadowCasterRange(const sim::SceneMesh& mesh, internal::usize index,
                                                      internal::u32 offset);
    void CollectShadowAtlasMeshCasters(const sim::RenderFrameOutput& frame, internal::usize retained_start,
                                       internal::usize world_start);
    void LogShadowCascadeState();
    void UploadShadowAtlasPass(const sim::RenderFrameOutput& frame, internal::UVec2 size, f32 shadow_dt,
                               internal::usize quad_batch_start, internal::usize retained_batch_start,
                               internal::usize world_batch_start, internal::usize fx_batch_start);
    bool UploadOverlayAndUiBatches(const sim::RenderFrameOutput& frame, internal::UVec2 size, f32 shadow_dt);
    bool UploadShadowCasterBuffer();
    bool UploadGeometryBuffers();
    bool PrepareUploads(const sim::RenderFrameOutput& frame, internal::UVec2 size,
                        const sim::HostBridge* retained_bridge);
    bool Prepare(internal::CommandListHandle cmd, const sim::RenderFrameOutput& frame, internal::UVec2 size,
                 const sim::HostBridge* retained_bridge);
    [[nodiscard]] internal::PipelineHandle PipelineFor(const PipelineQuery& query);
    [[nodiscard]] internal::PipelineHandle EnsureWorldPipeline(const PipelineQuery& query);
    bool IssueBatchDraw(internal::CommandListHandle cmd, const internal::Batch& batch,
                        internal::BufferHandle& bound_index_buffer);
    bool IssueRetainedDraw(internal::CommandListHandle cmd, const internal::Batch& batch,
                           internal::BufferHandle& bound_index_buffer);
    [[nodiscard]] BatchPipeline SelectBatchPipeline(const internal::Batch& batch, const DrawBatchArgs& args);
    [[nodiscard]] internal::SamplerHandle BatchSampler(const internal::Batch& batch) const noexcept;
    bool BindHdrMaterial(internal::CommandListHandle cmd, const internal::Batch& batch, bool preserve_receiver,
                         DrawBatchState& state);
    bool DrawBatch(internal::CommandListHandle cmd, const internal::Batch& batch, const DrawBatchArgs& args,
                   DrawBatchState& state);
    bool RenderBatchRange(internal::CommandListHandle cmd, const BatchRangeDesc& desc);
    bool RenderRadianceCascadesPass(internal::CommandListHandle cmd, internal::UVec2 extent);
    [[nodiscard]] internal::Vec2 ActiveCameraClipRange() const noexcept;
    [[nodiscard]] bool HasSampledSceneDepth() const noexcept;
    [[nodiscard]] LightAoUniforms BuildLightAoUniforms(internal::UVec2 extent, bool use_rc) const noexcept;
    bool RenderLightingAoShadowPass(internal::CommandListHandle cmd, internal::UVec2 extent, bool use_rc);
    bool RenderAuraSeedPass(internal::CommandListHandle cmd, internal::TextureHandle target, internal::UVec2 rt_extent,
                            internal::UVec2 logical_ext);
    bool RenderAuraFieldPass(internal::CommandListHandle cmd, internal::TextureHandle target,
                             internal::TextureHandle source0, internal::TextureHandle row_pass,
                             internal::UVec2 logical_ext, bool vertical);
    bool RenderAuraResolvePass(internal::CommandListHandle cmd, internal::TextureHandle target,
                               internal::TextureHandle field_tex, internal::TextureHandle seed_tex,
                               internal::TextureHandle lit_tex, internal::UVec2 logical_ext);
    FGResourceHandle ScheduleBloomPasses(internal::UVec2 extent, FGResourceHandle source, FGResourceHandle receiver,
                                         bool* ok);
    bool RenderCompositePass(internal::CommandListHandle cmd, internal::TextureHandle target,
                             internal::TextureHandle source_hdr, internal::TextureHandle bloom,
                             const Hd2dPassPlan& post_plan, internal::TextureHandle aura_resolved = {});
    bool RenderLdrScenePass(internal::CommandListHandle cmd, internal::TextureHandle target, internal::UVec2 extent,
                            DisplayRectPx rect, internal::Vec4 clear);
    struct HdrSceneResources {
        FGResourceHandle color;
        FGResourceHandle receiver;
        FGResourceHandle depth;
        FGResourceHandle target;
    };

    [[nodiscard]] bool CanUseRadianceCascades() const noexcept;
    [[nodiscard]] bool NeedsLightingPass(bool use_rc, bool palette_blend) const noexcept;
    [[nodiscard]] bool CanRenderOrganicAura() const noexcept;
    [[nodiscard]] HdrSceneResources ScheduleHdrScene(internal::TextureHandle target, internal::UVec2 extent,
                                                     internal::Vec4 clear, bool* ok_ptr);
    [[nodiscard]] FGResourceHandle ScheduleWorldLighting(const HdrSceneResources& resources, internal::UVec2 extent,
                                                         bool use_rc, bool* ok_ptr);
    bool RenderWorldHdToTarget(internal::CommandListHandle cmd, internal::TextureHandle target, internal::UVec2 extent,
                               internal::Vec4 clear, bool use_bloom);
    bool RenderUiOverlayPass(internal::CommandListHandle cmd, internal::TextureHandle target, internal::UVec2 extent,
                             DisplayRectPx present_dst, internal::Vec4 clear);
    bool RenderPresentScalePass(internal::CommandListHandle cmd, internal::TextureHandle target,
                                const ViewportPlan& plan);
    [[nodiscard]] internal::u64 ComputeWorldSceneCacheKey(internal::UVec2 rt_extent, internal::Vec4 clear, bool run_hdr,
                                                          bool use_bloom) const noexcept;
    bool RenderHdrCached(internal::CommandListHandle cmd, internal::TextureHandle target, internal::UVec2 extent,
                         const ViewportPlan& plan, internal::Vec4 clear);
    bool Render(internal::CommandListHandle cmd, internal::TextureHandle target, internal::UVec2 extent,
                const ViewportPlan& plan, internal::Vec4 clear);
};

} // namespace client
