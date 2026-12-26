// Real SDL3 SDL_GPU backend lifecycle and device capabilities.
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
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
    std::atomic<u32> api_major{0};
    std::atomic<u32> api_minor{0};
    std::atomic<bool> anisotropy{false};
    std::atomic<bool> depth_clamping{false};
    std::atomic<bool> clip_distance{false};
    std::atomic<bool> indirect_draw_first_instance{false};
    std::atomic<bool> constrained{false};

    void Store(const VulkanDeviceProfile& profile, bool is_constrained) noexcept {
        api_major.store(profile.api_major, std::memory_order_relaxed);
        api_minor.store(profile.api_minor, std::memory_order_relaxed);
        anisotropy.store(profile.anisotropy, std::memory_order_relaxed);
        depth_clamping.store(profile.depth_clamping, std::memory_order_relaxed);
        clip_distance.store(profile.clip_distance, std::memory_order_relaxed);
        indirect_draw_first_instance.store(profile.indirect_draw_first_instance, std::memory_order_relaxed);
        constrained.store(is_constrained, std::memory_order_relaxed);
    }

    void ApplyTo(DeviceCapabilities& caps) const noexcept {
        caps.vulkan_api_major = api_major.load(std::memory_order_relaxed);
        caps.vulkan_api_minor = api_minor.load(std::memory_order_relaxed);
        caps.supports_anisotropy = anisotropy.load(std::memory_order_relaxed);
        caps.supports_depth_clamping = depth_clamping.load(std::memory_order_relaxed);
        caps.supports_clip_distance = clip_distance.load(std::memory_order_relaxed);
        caps.supports_indirect_draw_first_instance = indirect_draw_first_instance.load(std::memory_order_relaxed);
        caps.is_constrained_backend = constrained.load(std::memory_order_relaxed);
    }
};

// Upgrade rule: bump profile/options (including SDL_GPUVulkanOptions::feature_list for Vulkan
// 1.1/1.2/1.3 features) only when adding rendering passes that consume them, and gate on caps.
constexpr std::array<VulkanDeviceProfile, 4> kVulkanProfiles{{
    {1u, 3u, true, false, false, false},
    {1u, 1u, true, false, false, false},
    {1u, 0u, true, false, false, false},
    {1u, 0u, false, false, false, false},
}};

NegotiatedVulkanState g_negotiated_vulkan{};

SDL_GPUDevice* TryCreateGpuDevice(const VulkanDeviceProfile& profile) {
    const SDL_PropertiesID props = SDL_CreateProperties();
    if (props == 0) return nullptr;
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, false);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
#if defined(SDL_PROP_GPU_DEVICE_CREATE_VULKAN_OPTIONS_POINTER)
    SDL_GPUVulkanOptions vk_opts{};
    vk_opts.vulkan_api_version = MakeVulkanApiVersion(profile.api_major, profile.api_minor);
    SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_VULKAN_OPTIONS_POINTER, &vk_opts);
#else
    (void)profile;
#endif
#if defined(SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN)
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN, profile.anisotropy);
#endif
#if defined(SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN)
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN, profile.depth_clamping);
#endif
#if defined(SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN)
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, profile.clip_distance);
#endif
#if defined(SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN)
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN,
                           profile.indirect_draw_first_instance);
#endif
    SDL_GPUDevice* gpu = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    return gpu;
}

[[nodiscard]] bool IsSoftwareDriver(StrView driver_name) noexcept {
    Str lower(driver_name);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower.find("llvmpipe") != Str::npos || lower.find("lavapipe") != Str::npos ||
           lower.find("swrast") != Str::npos || lower.find("swiftshader") != Str::npos;
}

[[nodiscard]] bool PreferPlatformDefaultGpuDriver() noexcept {
    const char* hint = SDL_GetHint(SDL_HINT_GPU_DRIVER);
    return hint != nullptr && *hint != '\0' && StrView{hint} != "vulkan";
}

} // namespace

Device::Device() : m_impl(std::make_unique<Impl>()) {
    m_impl->video_inited = SDL_InitSubSystem(SDL_INIT_VIDEO);
    VulkanDeviceProfile negotiated{.api_major = 0u};
    if (!PreferPlatformDefaultGpuDriver()) {
        for (const VulkanDeviceProfile& profile : kVulkanProfiles) {
            m_impl->gpu = TryCreateGpuDevice(profile);
            if (m_impl->gpu != nullptr) {
                negotiated = profile;
                break;
            }
        }
    }
    // Fall back to SDL3 default SPIR-V backend selection (Vulkan / MoltenVK / SDL_GPU_DRIVER).
    if (m_impl->gpu == nullptr) {
        m_impl->gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, nullptr);
        if (m_impl->gpu != nullptr) {
            negotiated.anisotropy = true;
        }
    }
    m_impl->vulkan_api_major = negotiated.api_major;
    m_impl->vulkan_api_minor = negotiated.api_minor;
    m_impl->anisotropy_supported = negotiated.anisotropy;
    m_impl->depth_clamping_supported = negotiated.depth_clamping;
    m_impl->clip_distance_supported = negotiated.clip_distance;
    m_impl->indirect_draw_first_instance_supported = negotiated.indirect_draw_first_instance;
    bool constrained = false;
    if (m_impl->gpu != nullptr) {
        const char* drv = SDL_GetGPUDeviceDriver(m_impl->gpu);
        m_impl->driver = drv != nullptr ? Str(drv) : Str("sdl_gpu");
        bool sw_device = IsSoftwareDriver(m_impl->driver);
#if defined(SDL_PROP_GPU_DEVICE_NAME_STRING)
        const SDL_PropertiesID dev_props = SDL_GetGPUDeviceProperties(m_impl->gpu);
        if (dev_props != 0) {
            const char* dev_name = SDL_GetStringProperty(dev_props, SDL_PROP_GPU_DEVICE_NAME_STRING, nullptr);
            if (dev_name != nullptr && IsSoftwareDriver(dev_name)) {
                sw_device = true;
            }
        }
#endif
        const bool vk10_no_aniso = negotiated.api_major == 1u && negotiated.api_minor == 0u && !negotiated.anisotropy;
        constrained = vk10_no_aniso || sw_device;
        SDL_LogInfo(SDL_LOG_CATEGORY_RENDER, "SDL_GPU driver=%s api=%u.%u aniso=%d constrained=%d",
                    m_impl->driver.c_str(), negotiated.api_major, negotiated.api_minor, negotiated.anisotropy ? 1 : 0,
                    constrained ? 1 : 0);
    } else {
        m_impl->driver = Str("unavailable");
        constrained = true;
    }
    g_negotiated_vulkan.Store(negotiated, constrained);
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
    g_negotiated_vulkan.ApplyTo(caps);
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
