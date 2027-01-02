#pragma once

#include <engine/client/render/display_layout.hpp>
#include <engine/client/render/frame_pacer.hpp>
#include <engine/client/render/hd2d_post.hpp>
#include <engine/client/render/presentation.hpp>
#include <engine/client/render/visual_fx.hpp>
#include <engine/client/render/world_lighting.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/modding/sprite_extensions.hpp>
#include <engine/rhi/types.hpp>

#include <memory>

namespace core {
class JobSystem;
}

namespace io {
class Vfs;
}

namespace sim {
struct HostBridge;
struct RenderFrameOutput;
} // namespace sim

namespace client {
struct UiFonts;

class VisualFxSystem;
class WeatherParticlePool;

// Keep the native window alive until the renderer has released the swapchain.
class Renderer {
public:
    Renderer();
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    [[nodiscard]] static usize QuadCapacity() noexcept;

    // A null window selects offscreen rendering and enables readback.
    [[nodiscard]] bool Open(void* window, const UiFonts* fonts = nullptr,
                            PresentationFilter filter = PresentationFilter::Nearest, cstr shader_override_dir = nullptr,
                            core::JobSystem* jobs = nullptr, cstr shader_cache_dir = nullptr);
    [[nodiscard]] bool Draw(const sim::RenderFrameOutput& frame, u32 width, u32 height, cstr png_path = nullptr,
                            const sim::HostBridge* retained_bridge = nullptr);
    [[nodiscard]] bool ReadOffscreenRgba8(MutByteSpan pixels);
    void DrainRetiredMeshes(sim::HostBridge& bridge) noexcept;
    void SetPostConfig(const Hd2dPostConfig& config) noexcept;
    void SetDisplayConfig(const DisplayConfig& config) noexcept;
    void SetCompareSplit(f32 split_x) noexcept;
    [[nodiscard]] f32 CompareSplit() const noexcept;
    [[nodiscard]] ViewportPlan ResolveViewport(u32 width, u32 height,
                                               bool camera_allow_widescreen = true) const noexcept;
    // Atomically recompiles all scene and present shaders and rebuilds GPU pipelines.
    // On any compile or pipeline failure, existing working pipelines remain active.
    [[nodiscard]] bool ReloadShaders(cstr shader_override_dir = nullptr);
    [[nodiscard]] u64 ShaderReloadCount() const noexcept;
    [[nodiscard]] core::StrView LastShaderError() const noexcept;
    [[nodiscard]] const rhi::DeviceCapabilities& Caps() const noexcept;
    [[nodiscard]] core::StrView DriverName() const noexcept;
    [[nodiscard]] bool AnisotropyEnabled() const noexcept;

    [[nodiscard]] VisualFxSystem& VisualFx() noexcept;
    [[nodiscard]] const VisualFxSystem& VisualFx() const noexcept;
    [[nodiscard]] WeatherParticlePool& WeatherParticles() noexcept;
    [[nodiscard]] const WeatherParticlePool& WeatherParticles() const noexcept;
    VisualDispatchResult DispatchAliveWorldCue(AliveWorldCue cue, core::Vec2 screen_pos, f32 view_z = 0.0f) noexcept;
    bool SubmitLocalLight(const LocalLightSlot& light) noexcept;
    bool SubmitShadowCaster(const ShadowCasterDesc& caster) noexcept;
    void StepVisualFx(f32 dt_sec, core::Vec2 cam_delta_norm = {}) noexcept;
    // Rebase the presentation clock after a seek without carrying impulses from the previous timeline.
    void SeekVisualFx(f32 elapsed_sec) noexcept;

    [[nodiscard]] SceneContinuityController& Continuity() noexcept;
    [[nodiscard]] const SceneContinuityController& Continuity() const noexcept;
    void BeginPresentationPhase(PresentationPhase phase, const ContinuitySnapshot& target,
                                f32 blend_sec = SceneContinuityController::kDefaultBlendSec) noexcept;
    void BeginSubstatePreserve(PresentationPhase phase) noexcept;
    void NotifySceneWarp(PresentationPhase phase, const ContinuitySnapshot& target) noexcept;

    [[nodiscard]] core::Expected<usize, core::Str> ReloadSpriteExtensions(const io::Vfs& vfs);
    [[nodiscard]] modding::SpriteExtensionRegistry& SpriteExtensions() noexcept;
    [[nodiscard]] const modding::SpriteExtensionRegistry& SpriteExtensions() const noexcept;
    void SetSpriteExtensionHook(modding::SpriteExtensionScriptHook hook) noexcept;
    void SetActiveAreaId(u32 area_id) noexcept;
    [[nodiscard]] const WorldLightingState& ActiveWorldLighting() const noexcept;

    [[nodiscard]] usize LastPostPassCount() const noexcept;
    [[nodiscard]] u64 SceneColorCacheHits() const noexcept;
    [[nodiscard]] u64 SceneColorCacheMisses() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace client
