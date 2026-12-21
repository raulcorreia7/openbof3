// Real SDL3 SDL_GPU backend lifecycle and device capabilities.
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <memory>

namespace engine::rhi {

using namespace sdl_gpu_detail;

Device::Device() : impl_(std::make_unique<Impl>()) {
    impl_->video_inited = SDL_InitSubSystem(SDL_INIT_VIDEO);
    impl_->gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, nullptr);
    if (impl_->gpu != nullptr) {
        const char* drv = SDL_GetGPUDeviceDriver(impl_->gpu);
        impl_->driver = drv != nullptr ? Str(drv) : Str("sdl_gpu");
    } else {
        impl_->driver = Str("unavailable");
    }
}

Device::~Device() {
    if (impl_ == nullptr) return;
    if (impl_->gpu != nullptr) {
        if (impl_->staging_buf != nullptr) {
            if (impl_->staging_mapped != nullptr) {
                SDL_UnmapGPUTransferBuffer(impl_->gpu, impl_->staging_buf);
                impl_->staging_mapped = nullptr;
            }
            SDL_ReleaseGPUTransferBuffer(impl_->gpu, impl_->staging_buf);
            impl_->staging_buf = nullptr;
            impl_->staging_cap = 0;
        }
        if (impl_->readback_buf != nullptr) {
            SDL_ReleaseGPUTransferBuffer(impl_->gpu, impl_->readback_buf);
            impl_->readback_buf = nullptr;
            impl_->readback_cap = 0;
        }
        while (!impl_->live_pipelines.empty()) destroy_pipeline(impl_->live_pipelines.back());
        while (!impl_->live_samplers.empty()) destroy_sampler(impl_->live_samplers.back());
        while (!impl_->live_textures.empty()) destroy_texture(impl_->live_textures.back());
        while (!impl_->live_buffers.empty()) destroy_buffer(impl_->live_buffers.back());
        SDL_DestroyGPUDevice(impl_->gpu);
        impl_->gpu = nullptr;
    }
    if (impl_->video_inited) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        impl_->video_inited = false;
    }
}

RhiBackendKind Device::backend() noexcept {
    return RhiBackendKind::SdlGpu;
}

DeviceCapabilities Device::capabilities() noexcept {
    return DeviceCapabilities{
        kSdlMaxFragmentSamplers, kSdlMaxUniformSlots, kSdlMaxUniformSlots, kSdlMaxUniformBytes, true, true, true};
}

StrView Device::driver_name() const noexcept {
    return impl_->driver;
}

bool Device::is_ready() const noexcept {
    return impl_->gpu != nullptr;
}

bool Device::supports_ray_queries() const noexcept {
    return impl_->ray_queries_supported;
}

void Device::set_ray_query_support(bool supported) noexcept {
    impl_->ray_queries_supported = supported;
}

} // namespace engine::rhi
