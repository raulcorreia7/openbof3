#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include "gpu/scene.h"
#include "gpu/video.h"

#include <ankerl/unordered_dense.h>
#include <array>
#include <sdk/game_api.hpp>
#include <span>
#include <vector>

namespace bof3::bridge {

// Translates psx::IVideo GP0/VRAM frames into OpenBOF's modern rendering ABI
// (render, 2D draw list, draw metadata, environment, local lights, shadow casters)
// while keeping a bit-exact canonical 1024x512 software VRAM for readbacks and snapshots.
class VideoBridge final : public psx::IVideo {
public:
    static constexpr ::core::usize kVramTexels = psx::kCanonicalVRAMWidth * psx::kCanonicalVRAMHeight;
    static constexpr ::core::usize kPageSlots = 32u;    // 16 x 2 blocks of 64x256 halfwords
    static constexpr ::core::usize kClutRowSlots = 64u; // 64 x 16-halfword CLUT slots per row
    static constexpr ::core::usize kClutTotalSlots = psx::kCanonicalVRAMHeight * kClutRowSlots;
    static constexpr ::core::usize kMaxTextureCacheSlots = 256u;

    VideoBridge();
    ~VideoBridge() override = default;

    VideoBridge(const VideoBridge&) = delete;
    VideoBridge& operator=(const VideoBridge&) = delete;

    // psx::IVideo overrides
    void Reset() override;
    void HardReset() override;
    void DisplayEnable(bool on) override;
    void DisplayArea(::core::u32 x, ::core::u32 y) override;
    void DisplayHorizontalRange(::core::u32 start, ::core::u32 end) override;
    void DisplayVerticalRange(::core::u32 start, ::core::u32 end) override;
    void SetDisplayMode(const psx::VideoDisplayMode& mode) override;
    void SetTexpageMode(const psx::VideoTexpageMode& mode) override;
    void SetTextureWindow(::core::u32 mask_x, ::core::u32 mask_y, ::core::u32 off_x, ::core::u32 off_y) override;
    void SetSceneLayer(psx::SceneLayer layer, FieldEnvironment environment) override;
    void SetDrawBucket(psx::DrawBucket bucket) override;
    void CaptureScene(std::vector<::core::u8>& out) override;
    void RestoreScene(std::span<const ::core::u8> in) override;
    void SetViewportClip(bool enabled) override;
    void SetAreaStart(::core::i32 x, ::core::i32 y) override;
    void SetAreaEnd(::core::i32 x, ::core::i32 y) override;
    void SetOffset(::core::i32 x, ::core::i32 y) override;
    void SetMask(::core::i32 set_mask, ::core::i32 check_mask) override;
    void ClearImage(const psx::VideoRect& rect, ::core::u8 r, ::core::u8 g, ::core::u8 b) override;
    void LoadImage(const psx::VideoRect& rect, const ::core::u32* pixels) override;
    void StoreImage(const psx::VideoRect& rect, ::core::u32* pixels) override;
    void MoveImage(const psx::VideoRect& rect, ::core::u32 dst_x, ::core::u32 dst_y) override;
    ::core::i32 PushPrim(const ::core::u32* packets, ::core::i32 max_len) override;
    void FlushBuffer() override;
    ::core::i32 ExequeSync() override;

    [[nodiscard]] psx::FrameInfo GetFrameInfo() const override;
    [[nodiscard]] bool CaptureSnapshot(std::vector<::core::u8>& vram_out, std::vector<::core::u8>& gpu_out) override;
    [[nodiscard]] bool ValidateSnapshot(std::span<const ::core::u8> vram_in,
                                        std::span<const ::core::u8> gpu_in) const noexcept override;
    [[nodiscard]] bool RestoreSnapshot(std::span<const ::core::u8> vram_in,
                                       std::span<const ::core::u8> gpu_in) override;

    // Frame lifecycle & host render submission
    void ConfigureWidescreen(::core::u32 viewport_w, ::core::u32 viewport_h, bool vanilla,
                             bool wide_boss_framing = true) noexcept;
    void BeginFrame() noexcept;
    void EndFrame() noexcept;
    void FlushToEngine(const sdk::HostServiceTable& services, ::core::u32 viewport_w, ::core::u32 viewport_h,
                       bool vanilla);
    void FlushToEngine(const sdk::HostServiceTable* services, ::core::u32 viewport_w, ::core::u32 viewport_h,
                       bool vanilla);

    // Optional direct RGBA8 movie frame hook (supplements VRAM RGB24 display mode).
    void SubmitMovieFrame(const ::core::u8* rgba8, ::core::u32 width, ::core::u32 height, bool active) noexcept;

    // Bit-exact software VRAM inspection.
    void ReadVram(::core::u32 x, ::core::u32 y, ::core::u32 w, ::core::u32 h, ::core::u16* dst) const noexcept;
    [[nodiscard]] ::core::Span<const ::core::u16> Vram() const noexcept { return m_vram; }

    // Telemetry & diagnostics
    [[nodiscard]] const FieldEnvironment& LastFieldEnvironment() const noexcept { return m_last_field_env; }
    [[nodiscard]] ::core::u64 FrameCounter() const noexcept { return m_frame_counter; }
    [[nodiscard]] ::core::usize LastPrimitiveCount() const noexcept { return m_last_primitive_count; }
    [[nodiscard]] ::core::u64 TextureCacheHits() const noexcept { return m_tex_cache_hits; }
    [[nodiscard]] ::core::u64 TextureCacheUploads() const noexcept { return m_tex_cache_uploads; }

private:
    enum class StpMaskMode : ::core::u8 {
        AllOpaque = 0u,
        Stp0Only = 1u,
        Stp1Only = 2u,
    };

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

    struct RecordedPrim {
        ::core::u32 first_vertex = 0u;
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
        ::core::u8 battle_role = 0u;
        bool owner_anchored = false;
        bool owner_raised = false;
        bool owner_sprite = false;
        psx::HiddenSlots painted_shadow{};
    };

    struct ChrysmLightAccum {
        ::core::f32 sum_wx = 0.0f;
        ::core::f32 sum_wy = 0.0f;
        ::core::f32 sum_wz = 0.0f;
        ::core::f32 weight = 0.0f;
        ::core::f32 min_x = 1e9f;
        ::core::f32 max_x = -1e9f;
        ::core::f32 min_y = 1e9f;
        ::core::f32 max_y = -1e9f;
    };

    struct DisplayPageBuffer {
        std::vector<RecordedVertex> vertices;
        std::vector<RecordedPrim> prims;
        FieldEnvironment field_env{};
        sdk::ColorRGBA clear_color{0.0f, 0.0f, 0.0f, 1.0f};
        ::core::i32 origin_y = 0;
        bool has_field_env = false;
        bool has_direct_vram_bg = false;
        bool started_this_frame = false;
        bool dirty_since_present = false;
    };

    struct TexCacheSlot {
        ::core::u64 key = 0u;
        ::core::u64 tex_id = 0u;
        ::core::u64 page_gen = 0u;
        ::core::u64 clut_gen = 0u;
        ::core::u64 last_used_frame = 0u;
        bool occupied = false;
        bool has_stp0 = false;
        bool has_stp1 = false;
    };

    struct MeshBatchSlice {
        ::core::usize vertex_offset = 0u;
        ::core::usize vertex_count = 0u;
        ::core::usize index_offset = 0u;
        ::core::usize index_count = 0u;
        sdk::MeshDraw proto{};
        sdk::DrawMeta meta{};
    };

    struct MovieFrameRef {
        const ::core::u8* rgba8 = nullptr;
        ::core::u32 width = 0u;
        ::core::u32 height = 0u;
        bool active = false;
    };

    void MarkVramRectDirty(::core::i32 x, ::core::i32 y, ::core::i32 w, ::core::i32 h) noexcept;
    [[nodiscard]] ::core::u64 ComputePageGen(::core::u32 tx, ::core::u32 ty, ::core::u32 bpp) const noexcept;
    [[nodiscard]] ::core::u64 ComputeClutGen(::core::u32 bpp, ::core::u16 clut) const noexcept;
    [[nodiscard]] ::core::i32 ActiveDrawPageIndex() const noexcept;
    [[nodiscard]] bool IsOffscreenDrawTarget() const noexcept;
    void PreparePageForDraw(::core::i32 page_idx) noexcept;

    ::core::i32 DecodePolygon(const ::core::u32* packets, ::core::i32 max_len, ::core::u8 code);
    ::core::i32 DecodeRect(const ::core::u32* packets, ::core::i32 max_len, ::core::u8 code);
    ::core::i32 DecodeLine(const ::core::u32* packets, ::core::i32 max_len, ::core::u8 code);
    void EmitLineQuad(::core::f32 x0, ::core::f32 y0, ::core::f32 x1, ::core::f32 y1, ::core::u32 c0, ::core::u32 c1,
                      bool semi, ::core::i32 page_idx);

    [[nodiscard]] const TexCacheSlot* ResolveTexture(const sdk::HostServiceTable& services, ::core::u16 tpage,
                                                     ::core::u16 clut, ::core::u32 twin, StpMaskMode mask_mode,
                                                     psx::HiddenSlots hidden_slots);
    void DecodeTexturePageRgba8(::core::u16 tpage, ::core::u16 clut, ::core::u32 twin, StpMaskMode mask_mode,
                                psx::HiddenSlots hidden_slots, bool& out_has_stp0, bool& out_has_stp1) noexcept;
    [[nodiscard]] ::core::u16 SampleVramTexelRgb555(::core::u16 tpage, ::core::u16 clut, ::core::u32 twin,
                                                    ::core::f32 u_f, ::core::f32 v_f) const noexcept;
    [[nodiscard]] sdk::ColorRGBA SamplePrimEffectiveRgb(const DisplayPageBuffer& page,
                                                        const RecordedPrim& prim) const noexcept;
    void EnsureWhiteTexture(const sdk::HostServiceTable& services);
    [[nodiscard]] bool UploadVramDisplayTexture(const sdk::HostServiceTable& services, bool rgb24, ::core::i32 disp_x,
                                                ::core::i32 disp_y, ::core::i32 disp_w, ::core::i32 disp_h);

    void SubmitEnvironmentAndAux(const sdk::HostServiceTable& services, const DisplayPageBuffer& page,
                                 ::core::u32 viewport_w, ::core::u32 viewport_h, bool vanilla, bool widescreen_active,
                                 ::core::f32 wide_margin, ::core::f32 vis_w, ::core::f32 base_h,
                                 const ChrysmLightAccum& chrysm);

    psx::GPURegisters m_gpu{};
    std::array<::core::u16, kVramTexels> m_vram{};
    std::array<::core::u64, kPageSlots> m_page_gen{};
    std::array<::core::u64, kClutTotalSlots> m_clut_slot_gen{};
    ::core::u64 m_vram_gen = 1u;

    std::array<DisplayPageBuffer, 2u> m_pages{};
    ::core::i32 m_last_drawn_page = 0;

    psx::SceneLayer m_scene_layer = psx::SceneLayer::Inactive;
    psx::DrawBucket m_draw_bucket = psx::DrawBucket::Unknown;
    FieldEnvironment m_current_field_env{};
    FieldEnvironment m_last_field_env{};
    bool m_viewport_clip = false;

    std::array<TexCacheSlot, kMaxTextureCacheSlots> m_tex_slots{};
    ankerl::unordered_dense::map<::core::u64, ::core::u32> m_tex_by_key;
    std::vector<::core::u8> m_tex_decode_scratch;
    std::vector<::core::u8> m_display_rgba_scratch;
    bool m_white_uploaded = false;
    ::core::u64 m_last_vram_bg_gen = 0u;
    ::core::u64 m_last_vram_bg_key = 0u;
    MovieFrameRef m_movie_frame{};

    std::vector<sdk::MeshVertex> m_flush_vertices;
    std::vector<::core::u32> m_flush_indices;
    std::vector<MeshBatchSlice> m_flush_slices;
    std::vector<sdk::MeshDraw> m_flush_meshes;
    std::vector<sdk::DrawMeta> m_flush_meta;
    std::vector<sdk::SpriteDraw> m_flush_sprites;
    std::vector<sdk::LocalLight> m_flush_lights;
    std::vector<sdk::ShadowCaster> m_flush_casters;

    ::core::u64 m_frame_counter = 0u;
    ::core::u64 m_camera_cut_epoch = 1u;
    ::core::u64 m_warp_epoch = 1u;
    ::core::u16 m_last_area_id = 0u;
    SceneEnvironment m_last_region = SceneDefault;
    ::core::usize m_last_primitive_count = 0u;
    ::core::u64 m_tex_cache_hits = 0u;
    ::core::u64 m_tex_cache_uploads = 0u;
};

using OpenBofVideoBackend = VideoBridge;

} // namespace bof3::bridge
