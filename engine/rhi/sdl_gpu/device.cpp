// Real SDL3 SDL_GPU backend lifecycle and device capabilities.
#include <engine/core/hardware_caps.hpp>
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <algorithm>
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

struct ProbedGpuFeatures {
    u32 shader_formats = 0u;
    bool r8_textures = true;
    bool hdr_float = true;
    bool r11g11b10_float = false;
    bool depth_mrt = true;
    bool msaa_4x = true;
    bool software_rasterizer = false;
    bool is_swiftshader = false;
    bool is_handheld_apu = false;
    bool is_low_power_igpu = false;
};

struct NegotiatedVulkanState {
    std::atomic<u32> api_major{0};
    std::atomic<u32> api_minor{0};
    std::atomic<u32> shader_formats{0};
    std::atomic<bool> anisotropy{false};
    std::atomic<bool> depth_clamping{false};
    std::atomic<bool> clip_distance{false};
    std::atomic<bool> indirect_draw_first_instance{false};
    std::atomic<bool> r8_textures{true};
    std::atomic<bool> hdr_float{true};
    std::atomic<bool> r11g11b10_float{false};
    std::atomic<bool> depth_mrt{true};
    std::atomic<bool> msaa_4x{true};
    std::atomic<bool> software_rasterizer{false};
    std::atomic<bool> swiftshader{false};
    std::atomic<bool> handheld_apu{false};
    std::atomic<bool> low_power_igpu{false};
    std::atomic<bool> constrained{false};
    std::atomic<u32> max_texture_dim{kDefaultMaxTextureDim};

    void Store(const VulkanDeviceProfile& profile, const ProbedGpuFeatures& probed, bool is_constrained) noexcept {
        api_major.store(profile.api_major, std::memory_order_relaxed);
        api_minor.store(profile.api_minor, std::memory_order_relaxed);
        shader_formats.store(probed.shader_formats, std::memory_order_relaxed);
        anisotropy.store(profile.anisotropy, std::memory_order_relaxed);
        depth_clamping.store(profile.depth_clamping, std::memory_order_relaxed);
        clip_distance.store(profile.clip_distance, std::memory_order_relaxed);
        indirect_draw_first_instance.store(profile.indirect_draw_first_instance, std::memory_order_relaxed);
        r8_textures.store(probed.r8_textures, std::memory_order_relaxed);
        hdr_float.store(probed.hdr_float, std::memory_order_relaxed);
        r11g11b10_float.store(probed.r11g11b10_float, std::memory_order_relaxed);
        depth_mrt.store(probed.depth_mrt, std::memory_order_relaxed);
        msaa_4x.store(probed.msaa_4x, std::memory_order_relaxed);
        software_rasterizer.store(probed.software_rasterizer, std::memory_order_relaxed);
        swiftshader.store(probed.is_swiftshader, std::memory_order_relaxed);
        handheld_apu.store(probed.is_handheld_apu, std::memory_order_relaxed);
        low_power_igpu.store(probed.is_low_power_igpu, std::memory_order_relaxed);
        constrained.store(is_constrained, std::memory_order_relaxed);
        max_texture_dim.store(probed.is_swiftshader ? kSwiftShaderMaxTextureDim : kDefaultMaxTextureDim,
                              std::memory_order_relaxed);
    }

    void ApplyTo(DeviceCapabilities& caps) const noexcept {
        caps.vulkan_api_major = api_major.load(std::memory_order_relaxed);
        caps.vulkan_api_minor = api_minor.load(std::memory_order_relaxed);
        caps.supported_shader_formats = shader_formats.load(std::memory_order_relaxed);
        caps.supports_anisotropy = anisotropy.load(std::memory_order_relaxed);
        caps.supports_depth_clamping = depth_clamping.load(std::memory_order_relaxed);
        caps.supports_clip_distance = clip_distance.load(std::memory_order_relaxed);
        caps.supports_indirect_draw_first_instance = indirect_draw_first_instance.load(std::memory_order_relaxed);
        caps.supports_r8_textures = r8_textures.load(std::memory_order_relaxed);
        caps.supports_hdr_float = hdr_float.load(std::memory_order_relaxed);
        caps.supports_r11g11b10_float = r11g11b10_float.load(std::memory_order_relaxed);
        caps.supports_depth_mrt = depth_mrt.load(std::memory_order_relaxed);
        caps.supports_msaa_4x = msaa_4x.load(std::memory_order_relaxed);
        caps.is_software_rasterizer = software_rasterizer.load(std::memory_order_relaxed);
        caps.is_swiftshader = swiftshader.load(std::memory_order_relaxed);
        caps.is_handheld_apu = handheld_apu.load(std::memory_order_relaxed);
        caps.is_low_power_igpu = low_power_igpu.load(std::memory_order_relaxed);
        caps.is_constrained_backend = constrained.load(std::memory_order_relaxed);
        caps.max_texture_dim = max_texture_dim.load(std::memory_order_relaxed);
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
std::atomic<bool> g_gpu_debug_mode{false};

SDL_GPUDevice* TryCreateGpuDevice(const VulkanDeviceProfile& profile) {
    const SDL_PropertiesID props = SDL_CreateProperties();
    if (props == 0) return nullptr;
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN,
                           g_gpu_debug_mode.load(std::memory_order_relaxed));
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

constexpr SDL_GPUShaderFormat kAllShaderFormats =
    SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_MSL;

[[nodiscard]] bool InitVideoWithFallback() noexcept {
    if (SDL_InitSubSystem(SDL_INIT_VIDEO)) return true;
    const char* user_hint = SDL_GetHint(SDL_HINT_VIDEO_DRIVER);
    if (user_hint != nullptr && *user_hint != '\0') return false;
    constexpr std::array<const char*, 2> kFallbackDrivers = {"offscreen", "dummy"};
    return std::ranges::any_of(kFallbackDrivers, [](const char* fallback) noexcept {
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, fallback, SDL_HINT_NORMAL);
        return SDL_InitSubSystem(SDL_INIT_VIDEO);
    });
}

[[nodiscard]] bool ContainsSwiftShader(StrView text) noexcept {
    constexpr StrView kNeedle = "swiftshader";
    if (text.size() < kNeedle.size()) return false;
    for (usize i = 0; i + kNeedle.size() <= text.size(); ++i) {
        bool match = true;
        for (usize j = 0; j < kNeedle.size(); ++j) {
            char ch = text[i + j];
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
            if (ch != kNeedle[j]) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

[[nodiscard]] ProbedGpuFeatures ProbeGpuFeatures(SDL_GPUDevice* gpu, StrView driver_name) noexcept {
    ProbedGpuFeatures out{};
    if (gpu == nullptr) {
        out.r8_textures = false;
        out.hdr_float = false;
        out.depth_mrt = false;
        out.msaa_4x = false;
        out.software_rasterizer = true;
        return out;
    }
    const SDL_GPUShaderFormat fmts = SDL_GetGPUShaderFormats(gpu);
    if ((fmts & SDL_GPU_SHADERFORMAT_SPIRV) != 0u) out.shader_formats |= DeviceCapabilities::kShaderFormatSpirv;
    if ((fmts & SDL_GPU_SHADERFORMAT_DXIL) != 0u) out.shader_formats |= DeviceCapabilities::kShaderFormatDxil;
    if ((fmts & SDL_GPU_SHADERFORMAT_MSL) != 0u) out.shader_formats |= DeviceCapabilities::kShaderFormatMsl;

    out.r8_textures = SDL_GPUTextureSupportsFormat(gpu, SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTURETYPE_2D,
                                                   SDL_GPU_TEXTUREUSAGE_SAMPLER);
    out.hdr_float = SDL_GPUTextureSupportsFormat(gpu, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, SDL_GPU_TEXTURETYPE_2D,
                                                 SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    out.r11g11b10_float =
        SDL_GPUTextureSupportsFormat(gpu, SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT, SDL_GPU_TEXTURETYPE_2D,
                                     SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    out.depth_mrt = SDL_GPUTextureSupportsFormat(gpu, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTURETYPE_2D,
                                                 SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET);
    out.msaa_4x = SDL_GPUTextureSupportsSampleCount(gpu, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_SAMPLECOUNT_4);

    StrView adapter_name;
    StrView reported_driver;
#if defined(SDL_PROP_GPU_DEVICE_NAME_STRING)
    if (const SDL_PropertiesID dev_props = SDL_GetGPUDeviceProperties(gpu); dev_props != 0u) {
        const char* prop_name = SDL_GetStringProperty(dev_props, SDL_PROP_GPU_DEVICE_NAME_STRING, "");
        if (prop_name != nullptr) adapter_name = prop_name;
  #if defined(SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING)
        const char* prop_drv = SDL_GetStringProperty(dev_props, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING, "");
        if (prop_drv != nullptr) reported_driver = prop_drv;
  #endif
    }
#endif
    out.software_rasterizer = core::IsSoftwareGpuDriverName(driver_name) ||
                              core::IsSoftwareGpuDriverName(adapter_name) ||
                              core::IsSoftwareGpuDriverName(reported_driver);
    out.is_swiftshader =
        ContainsSwiftShader(driver_name) || ContainsSwiftShader(adapter_name) || ContainsSwiftShader(reported_driver);
    const char* steam_deck_env = SDL_getenv("SteamDeck");
    const bool steam_deck_host = steam_deck_env != nullptr && *steam_deck_env != '\0' && StrView{steam_deck_env} != "0";
    out.is_handheld_apu = steam_deck_host || core::IsHandheldGpuAdapterName(adapter_name, reported_driver);
    out.is_low_power_igpu = !out.is_handheld_apu && core::IsLowPowerIgpuAdapterName(adapter_name, reported_driver);
    return out;
}

[[nodiscard]] bool PreferPlatformDefaultGpuDriver() noexcept {
    const char* hint = SDL_GetHint(SDL_HINT_GPU_DRIVER);
    return hint != nullptr && *hint != '\0' && StrView{hint} != "vulkan";
}

} // namespace

void Device::ConfigureDevicePreferences(StrView driver, bool debug_mode) noexcept {
    g_gpu_debug_mode.store(debug_mode, std::memory_order_relaxed);
    if (driver == "vulkan" || driver == "metal" || driver == "d3d12") {
        const Str drv{driver};
        SDL_SetHintWithPriority(SDL_HINT_GPU_DRIVER, drv.c_str(), SDL_HINT_OVERRIDE);
    } else if (driver == "software") {
        SDL_SetHintWithPriority(SDL_HINT_GPU_DRIVER, "software", SDL_HINT_NORMAL);
    }
}

Device::Device() : m_impl(std::make_unique<Impl>()) {
    m_impl->video_inited = InitVideoWithFallback();
    const bool debug_mode = g_gpu_debug_mode.load(std::memory_order_relaxed);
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
    // Fall back to any native SDL3 GPU backend (D3D12 / Metal / Vulkan / MoltenVK / WARP).
    if (m_impl->gpu == nullptr) {
        m_impl->gpu = SDL_CreateGPUDevice(kAllShaderFormats, debug_mode, nullptr);
        if (m_impl->gpu == nullptr) {
            m_impl->gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, debug_mode, nullptr);
        }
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
    ProbedGpuFeatures probed{};
    if (m_impl->gpu != nullptr) {
        const char* drv = SDL_GetGPUDeviceDriver(m_impl->gpu);
        m_impl->driver = drv != nullptr ? Str(drv) : Str("sdl_gpu");
        probed = ProbeGpuFeatures(m_impl->gpu, m_impl->driver);
        const bool vk10_no_aniso = negotiated.api_major == 1u && negotiated.api_minor == 0u && !negotiated.anisotropy;
        constrained = vk10_no_aniso || probed.software_rasterizer || (!probed.hdr_float && !probed.r11g11b10_float);
        SDL_LogInfo(SDL_LOG_CATEGORY_RENDER,
                    "SDL_GPU driver=%s api=%u.%u aniso=%d hdr=%d r11g11b10=%d msaa4x=%d sw=%d handheld=%d igpu=%d "
                    "constrained=%d",
                    m_impl->driver.c_str(), negotiated.api_major, negotiated.api_minor, negotiated.anisotropy ? 1 : 0,
                    probed.hdr_float ? 1 : 0, probed.r11g11b10_float ? 1 : 0, probed.msaa_4x ? 1 : 0,
                    probed.software_rasterizer ? 1 : 0, probed.is_handheld_apu ? 1 : 0,
                    probed.is_low_power_igpu ? 1 : 0, constrained ? 1 : 0);
    } else {
        m_impl->driver = Str("unavailable");
        probed = ProbeGpuFeatures(nullptr, m_impl->driver);
        constrained = true;
    }
    m_impl->max_texture_dim = probed.is_swiftshader ? kSwiftShaderMaxTextureDim : kDefaultMaxTextureDim;
    g_negotiated_vulkan.Store(negotiated, probed, constrained);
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
