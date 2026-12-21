// Real bgfx Vulkan backend lifecycle and device capabilities.
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <SDL3/SDL.h>
#include <array>
#include <cstring>
#include <memory>

namespace engine::rhi {

using namespace bgfx_detail;

Device::Device() : impl_(std::make_unique<Impl>()) {
    impl_->video_inited = SDL_InitSubSystem(SDL_INIT_VIDEO);

    bgfx::Init init{};
    init.type = bgfx::RendererType::Vulkan;
    init.fallback = false;
    const char* video_drv = SDL_GetCurrentVideoDriver();
    if (video_drv != nullptr && std::strcmp(video_drv, "wayland") == 0) {
        init.platformData.type = bgfx::NativeWindowHandleType::Wayland;
    }
    init.swapChain.nwh = nullptr;
    init.swapChain.ndt = nullptr;
    init.swapChain.width = 0u;
    init.swapChain.height = 0u;
    init.debug = false;

    // Offscreen capture must finish renderer work on the calling thread. This keeps
    // startup allocations and debug output out of subsequent simulation records.
    if (video_drv && (std::strcmp(video_drv, "offscreen") == 0 || std::strcmp(video_drv, "dummy") == 0)) {
        (void)bgfx::renderFrame();
    }
    if (bgfx::init(init)) {
        impl_->bgfx_inited = true;
        const bgfx::Caps* caps = bgfx::getCaps();
        impl_->readback_view = static_cast<bgfx::ViewId>(caps->limits.maxViews - 1u);
        const char* name = bgfx::getRendererName(caps->rendererType);
        impl_->driver = name != nullptr ? Str(name) : Str("vulkan");
        for (u32 slot = 0u; slot < kMaxSamplerSlots; ++slot) {
            const std::array<char, 7> uname{'s', '_', 't', 'e', 'x', static_cast<char>('0' + slot), '\0'};
            impl_->sampler_uniforms[slot] = bgfx::createUniform(uname.data(), bgfx::UniformType::Sampler);
        }
        for (u32 slot = 0u; slot < kMaxUniformSlots; ++slot) {
            const std::array<char, 6> vname{'u', '_', 'v', 's', static_cast<char>('0' + slot), '\0'};
            const std::array<char, 6> fname{'u', '_', 'f', 's', static_cast<char>('0' + slot), '\0'};
            impl_->vs_uniform_handles[slot] =
                bgfx::createUniform(vname.data(), bgfx::UniformType::Vec4, static_cast<u16>(kVec4sPerUniformSlot));
            impl_->fs_uniform_handles[slot] =
                bgfx::createUniform(fname.data(), bgfx::UniformType::Vec4, static_cast<u16>(kVec4sPerUniformSlot));
        }
        // Finish the renderer's startup staging allocations before simulation begins.
        (void)bgfx::frame();
    } else {
        impl_->driver = Str("unavailable");
    }
}

Device::~Device() {
    if (impl_ == nullptr) return;
    if (impl_->bgfx_inited) {
        for (auto& [win, sc] : impl_->windows) {
            (void)win;
            if (bgfx::isValid(sc.fbh)) bgfx::destroy(sc.fbh);
        }
        impl_->windows.clear();

        for (auto& [key, fbh] : impl_->fb_cache) {
            (void)key;
            if (bgfx::isValid(fbh)) bgfx::destroy(fbh);
        }
        impl_->fb_cache.clear();

        for (UploadStagingTexture& staging : impl_->upload_staging_pool) {
            if (bgfx::isValid(staging.tex)) bgfx::destroy(staging.tex);
        }
        impl_->upload_staging_pool.clear();
        if (bgfx::isValid(impl_->readback_tex)) {
            bgfx::destroy(impl_->readback_tex);
            impl_->readback_tex = BGFX_INVALID_HANDLE;
        }
        while (!impl_->live_pipelines.empty()) destroy_pipeline(impl_->live_pipelines.back());
        while (!impl_->live_samplers.empty()) destroy_sampler(impl_->live_samplers.back());
        while (!impl_->live_textures.empty()) destroy_texture(impl_->live_textures.back());
        while (!impl_->live_buffers.empty()) destroy_buffer(impl_->live_buffers.back());
        for (bgfx::UniformHandle& uh : impl_->sampler_uniforms) {
            if (bgfx::isValid(uh)) {
                bgfx::destroy(uh);
                uh = BGFX_INVALID_HANDLE;
            }
        }
        for (bgfx::UniformHandle& uh : impl_->vs_uniform_handles) {
            if (bgfx::isValid(uh)) {
                bgfx::destroy(uh);
                uh = BGFX_INVALID_HANDLE;
            }
        }
        for (bgfx::UniformHandle& uh : impl_->fs_uniform_handles) {
            if (bgfx::isValid(uh)) {
                bgfx::destroy(uh);
                uh = BGFX_INVALID_HANDLE;
            }
        }
        bgfx::shutdown();
        impl_->bgfx_inited = false;
    }
    if (impl_->video_inited) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        impl_->video_inited = false;
    }
}

RhiBackendKind Device::backend() noexcept {
    return RhiBackendKind::Bgfx;
}

DeviceCapabilities Device::capabilities() noexcept {
    return DeviceCapabilities{
        kMaxSamplerSlots, kMaxUniformSlots, kMaxUniformSlots, kBytesPerUniformSlot, true, false, true};
}

StrView Device::driver_name() const noexcept {
    return impl_->driver;
}

bool Device::is_ready() const noexcept {
    return impl_->bgfx_inited;
}

bool Device::supports_ray_queries() const noexcept {
    return impl_->ray_queries_supported;
}

void Device::set_ray_query_support(bool supported) noexcept {
    impl_->ray_queries_supported = supported;
}

} // namespace engine::rhi
