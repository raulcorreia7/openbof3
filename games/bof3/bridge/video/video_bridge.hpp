#pragma once

// Clean psx::IVideo facade composing VramTextureCache, Gp0Decoder, SceneEmitter,
// and deterministic VBP1 display-page snapshot capture/restore.

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include "games/bof3/bridge/video/gp0_decoder.hpp"
#include "games/bof3/bridge/video/scene_emitter.hpp"
#include "games/bof3/bridge/video/vram_texture_cache.hpp"

#include <ankerl/unordered_dense.h>
#include <array>
#include <functional>
#include <span>
#include <vector>

namespace bof3::bridge {

struct PresentationTime {
    ::core::u64 tick = 0u;
    ::core::f64 alpha = 1.0;
};

// Presentation history never participates in saved GPU state or gameplay.
class FieldMotion {
public:
    void Reset() noexcept;
    [[nodiscard]] DisplayPageBuffer& Sample(DisplayPageBuffer& page, PresentationTime time);

private:
    struct Offset {
        ::core::f32 x;
        ::core::f32 y;
        ::core::f32 z = 0.0f;
        ::core::f32 sub_x = 0.0f;
        ::core::f32 sub_y = 0.0f;
    };
    void Advance(const DisplayPageBuffer& page, ::core::u64 tick);
    void Match(const RecordedPrim& prim, const DisplayPageBuffer& page);

    DisplayPageBuffer m_last;
    DisplayPageBuffer m_sample;
    ankerl::unordered_dense::map<::core::u64, ::core::usize> m_owners;
    std::vector<Offset> m_offsets;
    FieldEnvironment m_previous_environment{};
    ::core::u64 m_tick = 0u;
    ::core::u64 m_interval = 0u;
};

class VideoBridge final : public psx::IVideo {
public:
    static constexpr ::core::usize kVramTexels = VramTextureCache::kVramTexels;
    static constexpr ::core::usize kMaxTextureCacheSlots = VramTextureCache::kMaxCacheSlots;
    static constexpr ::core::u8 kAutoPresentationPhase = SceneEmitter::kAutoPresentationPhase;
    static constexpr psx::GPURegisters kResetGpuRegisters{
        .disp_w = psx::kRetailViewportWidth,
        .disp_h = psx::GPURegisters::kDefaultHeight,
        .area_end_x = psx::kRetailViewportWidth - 1,
        .area_end_y = psx::GPURegisters::kDefaultHeight - 1,
    };

    VideoBridge();
    ~VideoBridge() override = default;

    VideoBridge(const VideoBridge&) = delete;
    VideoBridge& operator=(const VideoBridge&) = delete;

    // psx::IVideo overrides
    void Reset() override;
    void HardReset() override;
    void DisplayEnable(bool on) override { m_gpu.disp_on = on; }
    void DisplayArea(::core::u32 x, ::core::u32 y) override {
        m_gpu.disp_x = static_cast<::core::i32>(x);
        m_gpu.disp_y = static_cast<::core::i32>(y);
    }
    void DisplayHorizontalRange(::core::u32 start, ::core::u32 end) override { m_gpu.SetHorizontalRange(start, end); }
    void DisplayVerticalRange(::core::u32 /*start*/, ::core::u32 /*end*/) override {}
    void SetDisplayMode(const psx::VideoDisplayMode& mode) override { m_gpu.SetDisplayMode(mode); }
    void SetTexpageMode(const psx::VideoTexpageMode& mode) override { m_gpu.SetTexpageMode(mode); }
    void SetTextureWindow(::core::u32 mask_x, ::core::u32 mask_y, ::core::u32 off_x, ::core::u32 off_y) override {
        m_gpu.SetTextureWindow(mask_x, mask_y, off_x, off_y);
    }
    void SetSceneLayer(psx::SceneLayer layer, FieldEnvironment environment) override;
    void SetDrawBucket(psx::DrawBucket bucket) override { m_draw_bucket = bucket; }
    void CaptureScene(std::vector<::core::u8>& out) override;
    void RestoreScene(std::span<const ::core::u8> in) override;
    // An empty result rejects the scene. The commit owns its decoded data and runs once while this bridge lives.
    [[nodiscard]] std::function<void()> StageScene(std::span<const ::core::u8> in);
    void SetViewportClip(bool enabled) override { m_viewport_clip = enabled; }
    void SetAreaStart(::core::i32 x, ::core::i32 y) override {
        m_gpu.area_start_x = x;
        m_gpu.area_start_y = y;
    }
    void SetAreaEnd(::core::i32 x, ::core::i32 y) override {
        m_gpu.area_end_x = x;
        m_gpu.area_end_y = y;
    }
    void SetOffset(::core::i32 x, ::core::i32 y) override;
    void SetMask(::core::i32 set_mask, ::core::i32 check_mask) override {
        m_gpu.set_mask = set_mask != 0;
        m_gpu.check_mask = check_mask != 0;
    }
    void ClearImage(const psx::VideoRect& rect, ::core::u8 r, ::core::u8 g, ::core::u8 b) override;
    void LoadImage(const psx::VideoRect& rect, const ::core::u32* pixels) override;
    void StoreImage(const psx::VideoRect& rect, ::core::u32* pixels) override { m_vram.StoreRect(rect, pixels); }
    void MoveImage(const psx::VideoRect& rect, ::core::u32 dst_x, ::core::u32 dst_y) override;
    ::core::i32 PushPrim(const ::core::u32* packets, ::core::i32 max_len) override;
    void FlushBuffer() override {}
    ::core::i32 ExequeSync() override { return 0; }

    [[nodiscard]] psx::FrameInfo GetFrameInfo() const override { return m_gpu.Frame(); }
    [[nodiscard]] bool CaptureSnapshot(std::vector<::core::u8>& vram_out, std::vector<::core::u8>& gpu_out) override;
    [[nodiscard]] bool ValidateSnapshot(std::span<const ::core::u8> vram_in,
                                        std::span<const ::core::u8> gpu_in) const noexcept override {
        return psx::GPURegisters::Decode(vram_in, gpu_in).has_value();
    }
    [[nodiscard]] bool RestoreSnapshot(std::span<const ::core::u8> vram_in,
                                       std::span<const ::core::u8> gpu_in) override;

    // Frame lifecycle, diagnostics, sprite composition, and host render submission
    void SetEnhancementPolicy(const EnhancementPolicy& policy) noexcept {
        m_policy = policy;
        m_emitter.SetEnhancementPolicy(policy);
    }
    [[nodiscard]] const EnhancementPolicy& Policy() const noexcept { return m_policy; }
    void SetPresentation(visuals::Presentation data) { m_emitter.SetPresentation(std::move(data)); }
    void SetVisualDiagnostics(const VisualDiagnosticsConfig& cfg) noexcept { m_emitter.SetVisualDiagnostics(cfg); }
    [[nodiscard]] const VisualDiagnosticsConfig& VisualDiagnostics() const noexcept {
        return m_emitter.VisualDiagnostics();
    }
    void SetSpriteCompositionRegistry(const SpriteCompositionRegistry* registry) noexcept {
        m_emitter.SetSpriteCompositionRegistry(registry);
    }
    void SetPresentationPhaseOverride(::core::u8 phase_override) noexcept {
        m_emitter.SetPresentationPhaseOverride(phase_override);
    }

    void ConfigureWidescreen(::core::u32 viewport_w, ::core::u32 viewport_h, bool vanilla,
                             bool wide_boss_framing = true) noexcept {
        Gp0Decoder::ConfigureWidescreen(viewport_w, viewport_h, vanilla, wide_boss_framing);
    }
    void BeginFrame() noexcept {
        for (auto& page : m_pages) page.started_this_frame = false;
    }
    void EndFrame() noexcept {
        ++m_frame_counter;
        if (m_restored_hold_frames > 0u) --m_restored_hold_frames;
    }
    void FlushToEngine(const sdk::HostServiceTable& services, ::core::u32 viewport_w, ::core::u32 viewport_h,
                       const EnhancementPolicy& policy, PresentationTime time = {});
    void FlushToEngine(const sdk::HostServiceTable& services, ::core::u32 viewport_w, ::core::u32 viewport_h,
                       bool vanilla) {
        FlushToEngine(services, viewport_w, viewport_h, EnhancementPolicyForMode(vanilla));
    }
    void FlushToEngine(const sdk::HostServiceTable* services, ::core::u32 viewport_w, ::core::u32 viewport_h,
                       bool vanilla) {
        if (services != nullptr) FlushToEngine(*services, viewport_w, viewport_h, EnhancementPolicyForMode(vanilla));
    }

    void SubmitMovieFrame(const ::core::u8* rgba8, ::core::u32 width, ::core::u32 height, bool active) noexcept {
        m_movie_frame = {rgba8, width, height, active && rgba8 != nullptr && width > 0u && height > 0u};
    }

    void ReadVram(::core::u32 x, ::core::u32 y, ::core::u32 w, ::core::u32 h, ::core::u16* dst) const noexcept {
        m_vram.ReadVram(x, y, w, h, dst);
    }
    [[nodiscard]] ::core::Span<const ::core::u16> Vram() const noexcept { return m_vram.Vram(); }
    [[nodiscard]] const DisplayPageBuffer& PresentPage() const noexcept {
        return m_pages[static_cast<::core::usize>(SelectPresentPageIndex())];
    }
    [[nodiscard]] DisplayPageBuffer& PresentPage() noexcept {
        return m_pages[static_cast<::core::usize>(SelectPresentPageIndex())];
    }

    [[nodiscard]] const FieldEnvironment& LastFieldEnvironment() const noexcept { return m_last_field_env; }
    [[nodiscard]] ::core::u64 FrameCounter() const noexcept { return m_frame_counter; }
    [[nodiscard]] ::core::usize LastPrimitiveCount() const noexcept { return m_last_primitive_count; }
    [[nodiscard]] ::core::u64 TextureCacheHits() const noexcept { return m_vram.Hits(); }
    [[nodiscard]] ::core::u64 TextureCacheUploads() const noexcept { return m_vram.Uploads(); }
    [[nodiscard]] ::core::usize TextureCacheSize() const noexcept { return m_vram.Size(); }

private:
    [[nodiscard]] ::core::i32 SelectPresentPageIndex() const noexcept;

    psx::GPURegisters m_gpu{};
    VramTextureCache m_vram{};
    Gp0Decoder m_decoder{};
    std::array<AuraEventClock, kSceneMaxBattleCombatants> m_aura_clocks{};
    SceneEmitter m_emitter{};
    FieldMotion m_motion;
    EnhancementPolicy m_policy = kEnhancedPolicy;

    std::array<DisplayPageBuffer, 2u> m_pages{};
    ::core::i32 m_last_drawn_page = 0;
    ::core::u8 m_restored_hold_frames = 0u;

    psx::SceneLayer m_scene_layer = psx::SceneLayer::Inactive;
    psx::DrawBucket m_draw_bucket = psx::DrawBucket::Unknown;
    FieldEnvironment m_current_field_env{};
    FieldEnvironment m_last_field_env{};
    bool m_viewport_clip = false;
    MovieFrameRef m_movie_frame{};

    ::core::u64 m_frame_counter = 0u;
    ::core::u64 m_camera_cut_epoch = 1u;
    ::core::u64 m_warp_epoch = 1u;
    ::core::u16 m_last_area_id = 0u;
    SceneEnvironment m_last_region = SceneDefault;
    ::core::usize m_last_primitive_count = 0u;
};

} // namespace bof3::bridge
