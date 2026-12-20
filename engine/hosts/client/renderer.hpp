#pragma once

#include <engine/core/types.hpp>

#include "presentation.hpp"

#include <memory>

namespace engine::sim {
struct RenderFrameOutput;
}

namespace engine::client {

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
                            PresentationFilter filter = PresentationFilter::Nearest);
    [[nodiscard]] bool draw(const sim::RenderFrameOutput& frame, u32 width, u32 height, cstr png_path = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace engine::client
