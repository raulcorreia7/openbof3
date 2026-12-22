#pragma once

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>

#include "presentation.hpp"

#include <memory>

namespace core {
class JobSystem;
}

namespace sim {
struct RenderFrameOutput;
}

namespace client {

// Keep the native window alive until the renderer has released the swapchain.
class Renderer {
public:
    Renderer();
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    [[nodiscard]] static usize quad_capacity() noexcept;

    // A null window selects offscreen rendering and enables PNG readback.
    [[nodiscard]] bool open(void* window, cstr font_path = nullptr,
                            PresentationFilter filter = PresentationFilter::Nearest, cstr shader_override_dir = nullptr,
                            core::JobSystem* jobs = nullptr);
    [[nodiscard]] bool draw(const sim::RenderFrameOutput& frame, u32 width, u32 height, cstr png_path = nullptr);
    // Atomically recompiles all scene and present shaders and rebuilds GPU pipelines.
    // On any compile or pipeline failure, existing working pipelines remain active.
    [[nodiscard]] bool reload_shaders(cstr shader_override_dir = nullptr);
    [[nodiscard]] u64 shader_reload_count() const noexcept;
    [[nodiscard]] core::StrView last_shader_error() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace client
