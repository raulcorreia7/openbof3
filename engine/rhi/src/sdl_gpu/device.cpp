// Real SDL3 SDL_GPU backend lifecycle and device capabilities.
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <array>
#include <atomic>
#include <memory>

namespace rhi {

using namespace detail;

namespace {

struct VulkanDeviceProfile {
    u32 api_major = 1u;
    u32 api_minor = 0u;
    bool anisotropy = false;
    bool depth_clamping = false;
    bool clip_distance = false;
    bool indirect_draw_first_instance = false;
};

struct NegotiatedVulkanState {
    u32 api_major = 0;
    u32 api_minor = 0;
    bool anisotropy = false;
    bool depth_clamping = false;
    bool clip_distance = false;
    bool indirect_draw_first_instance = false;
};

// Upgrade rule: bump profile/options (including SDL_GPUVulkanOptions::feature_list for Vulkan
// 1.1/1.2/1.3 features) only when adding rendering passes that consume them, and gate on caps.
constexpr std::array<VulkanDeviceProfile, 4> kVulkanProfiles{{
    {1u, 3u, true, false, false, false},
    {1u, 1u, true, false, false, false},
    {1u, 0u, true, false, false, false},
    {1u, 0u, false, false, false, false},
}};

std::atomic<u32> g_negotiated_api_major{0};
std::atomic<u32> g_negotiated_api_minor{0};
std::atomic<bool> g_negotiated_anisotropy{false};
std::atomic<bool> g_negotiated_depth_clamping{false};
std::atomic<bool> g_negotiated_clip_distance{false};
std::atomic<bool> g_negotiated_indirect_draw_first_instance{false};

SDL_GPUDevice* TryCreateGpuDevice(const VulkanDeviceProfile& profile) {
    const SDL_PropertiesID props = SDL_CreateProperties();
    if (props == 0) return nullptr;
    SDL_GPUVulkanOptions vk_opts{};
    vk_opts.vulkan_api_version = MakeVulkanApiVersion(profile.api_major, profile.api_minor);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, false);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
    SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_VULKAN_OPTIONS_POINTER, &vk_opts);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN, profile.anisotropy);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN, profile.depth_clamping);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, profile.clip_distance);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN,
                           profile.indirect_draw_first_instance);
    SDL_GPUDevice* gpu = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    return gpu;
}

} // namespace

Device::Device() : m_impl(std::make_unique<Impl>()) {
    m_impl->video_inited = SDL_InitSubSystem(SDL_INIT_VIDEO);
    NegotiatedVulkanState negotiated{};
    for (const VulkanDeviceProfile& profile : kVulkanProfiles) {
        m_impl->gpu = TryCreateGpuDevice(profile);
        if (m_impl->gpu != nullptr) {
            negotiated = {profile.api_major,      profile.api_minor,     profile.anisotropy,
                          profile.depth_clamping, profile.clip_distance, profile.indirect_draw_first_instance};
            break;
        }
    }
    m_impl->vulkan_api_major = negotiated.api_major;
    m_impl->vulkan_api_minor = negotiated.api_minor;
    m_impl->anisotropy_supported = negotiated.anisotropy;
    m_impl->depth_clamping_supported = negotiated.depth_clamping;
    m_impl->clip_distance_supported = negotiated.clip_distance;
    m_impl->indirect_draw_first_instance_supported = negotiated.indirect_draw_first_instance;
    g_negotiated_api_major.store(negotiated.api_major, std::memory_order_relaxed);
    g_negotiated_api_minor.store(negotiated.api_minor, std::memory_order_relaxed);
    g_negotiated_anisotropy.store(negotiated.anisotropy, std::memory_order_relaxed);
    g_negotiated_depth_clamping.store(negotiated.depth_clamping, std::memory_order_relaxed);
    g_negotiated_clip_distance.store(negotiated.clip_distance, std::memory_order_relaxed);
    g_negotiated_indirect_draw_first_instance.store(negotiated.indirect_draw_first_instance, std::memory_order_relaxed);
    if (m_impl->gpu != nullptr) {
        const char* drv = SDL_GetGPUDeviceDriver(m_impl->gpu);
        m_impl->driver = drv != nullptr ? Str(drv) : Str("sdl_gpu");
        SDL_LogInfo(SDL_LOG_CATEGORY_RENDER,
                    "SDL_GPU driver=%s api=%u.%u aniso=%d depth_clamp=%d clip_dist=%d indirect_fi=%d",
                    m_impl->driver.c_str(), negotiated.api_major, negotiated.api_minor, negotiated.anisotropy ? 1 : 0,
                    negotiated.depth_clamping ? 1 : 0, negotiated.clip_distance ? 1 : 0,
                    negotiated.indirect_draw_first_instance ? 1 : 0);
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
    DeviceCapabilities caps{};
    caps.max_fragment_samplers = kSdlMaxFragmentSamplers;
    caps.max_vertex_uniform_slots = kSdlMaxUniformSlots;
    caps.max_fragment_uniform_slots = kSdlMaxUniformSlots;
    caps.max_uniform_slot_bytes = kSdlMaxUniformBytes;
    caps.supports_instanced_draw = true;
    caps.supports_negative_vertex_offset = true;
    caps.supports_r8_textures = true;
    caps.supports_hdr_float = true;
    caps.supports_compute = true;
    caps.supports_depth_mrt = true;
    caps.supports_msaa_4x = true;
    caps.is_constrained_backend = false;
    caps.vulkan_api_major = g_negotiated_api_major.load(std::memory_order_relaxed);
    caps.vulkan_api_minor = g_negotiated_api_minor.load(std::memory_order_relaxed);
    caps.supports_anisotropy = g_negotiated_anisotropy.load(std::memory_order_relaxed);
    caps.supports_depth_clamping = g_negotiated_depth_clamping.load(std::memory_order_relaxed);
    caps.supports_clip_distance = g_negotiated_clip_distance.load(std::memory_order_relaxed);
    caps.supports_indirect_draw_first_instance =
        g_negotiated_indirect_draw_first_instance.load(std::memory_order_relaxed);
    caps.supports_async_compute = false;
    return caps;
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
