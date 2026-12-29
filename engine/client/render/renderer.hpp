#pragma once

#include <engine/client/render/display_layout.hpp>
#include <engine/client/render/hd2d_post.hpp>
#include <engine/client/render/presentation.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/strings.hpp>
#include <engine/rhi/types.hpp>

#include <memory>

namespace core {
class JobSystem;
}

namespace sim {
struct HostBridge;
struct RenderFrameOutput;
} // namespace sim

namespace client {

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

    // A null window selects offscreen rendering and enables PNG readback.
    [[nodiscard]] bool Open(void* window, cstr font_path = nullptr,
                            PresentationFilter filter = PresentationFilter::Nearest, cstr shader_override_dir = nullptr,
                            core::JobSystem* jobs = nullptr, cstr shader_cache_dir = nullptr);
    [[nodiscard]] bool Draw(const sim::RenderFrameOutput& frame, u32 width, u32 height, cstr png_path = nullptr,
                            const sim::HostBridge* retained_bridge = nullptr);
    void DrainRetiredMeshes(sim::HostBridge& bridge) noexcept;
    void SetPostConfig(const Hd2dPostConfig& config) noexcept;
    void SetDisplayConfig(const DisplayConfig& config) noexcept;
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
    void StepVisualFx(f32 dt_sec, core::Vec2 cam_delta_norm = {}) noexcept;
    [[nodiscard]] u64 SceneColorCacheHits() const noexcept;
    [[nodiscard]] u64 SceneColorCacheMisses() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace client
