// Real SDL3 SDL_GPU backend lifecycle and device capabilities.
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <memory>

namespace rhi {

using namespace detail;

Device::Device() : m_impl(std::make_unique<Impl>()) {
    m_impl->video_inited = SDL_InitSubSystem(SDL_INIT_VIDEO);
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, false);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, false);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN, false);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN, false);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN, false);
    m_impl->gpu = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    if (m_impl->gpu != nullptr) {
        const char* drv = SDL_GetGPUDeviceDriver(m_impl->gpu);
        m_impl->driver = drv != nullptr ? Str(drv) : Str("sdl_gpu");
    } else {
        m_impl->driver = Str("unavailable");
    }
}

Device::~Device() {
    if (m_impl == nullptr) return;
    if (m_impl->gpu != nullptr) {
        if (m_impl->staging_buf != nullptr) {
            if (m_impl->staging_mapped != nullptr) {
                SDL_UnmapGPUTransferBuffer(m_impl->gpu, m_impl->staging_buf);
                m_impl->staging_mapped = nullptr;
            }
            SDL_ReleaseGPUTransferBuffer(m_impl->gpu, m_impl->staging_buf);
            m_impl->staging_buf = nullptr;
            m_impl->staging_cap = 0;
        }
        if (m_impl->readback_buf != nullptr) {
            SDL_ReleaseGPUTransferBuffer(m_impl->gpu, m_impl->readback_buf);
            m_impl->readback_buf = nullptr;
            m_impl->readback_cap = 0;
        }
        while (!m_impl->live_pipelines.empty()) DestroyPipeline(m_impl->live_pipelines.back());
        while (!m_impl->live_samplers.empty()) DestroySampler(m_impl->live_samplers.back());
        while (!m_impl->live_textures.empty()) DestroyTexture(m_impl->live_textures.back());
        while (!m_impl->live_buffers.empty()) DestroyBuffer(m_impl->live_buffers.back());
        SDL_DestroyGPUDevice(m_impl->gpu);
        m_impl->gpu = nullptr;
    }
    if (m_impl->video_inited) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        m_impl->video_inited = false;
    }
}

RHIBackendKind Device::Backend() noexcept {
    return RHIBackendKind::SDLGPU;
}

DeviceCapabilities Device::Capabilities() noexcept {
    return DeviceCapabilities{kSdlMaxFragmentSamplers,
                              kSdlMaxUniformSlots,
                              kSdlMaxUniformSlots,
                              kSdlMaxUniformBytes,
                              true,
                              true,
                              true,
                              true,
                              true,
                              true,
                              true,
                              false};
}

StrView Device::DriverName() const noexcept {
    return m_impl->driver;
}

bool Device::IsReady() const noexcept {
    return m_impl->gpu != nullptr;
}

bool Device::SupportsRayQueries() const noexcept {
    return m_impl->ray_queries_supported;
}

void Device::SetRayQuerySupport(bool supported) noexcept {
    m_impl->ray_queries_supported = supported;
}

} // namespace rhi
