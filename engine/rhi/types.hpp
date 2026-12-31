#pragma once

#include <engine/core/strings.hpp>

namespace rhi {

using core::f32;
using core::Handle;
using core::i32;
using core::Str;
using core::StrID;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;

struct BufferTag {};
struct TextureTag {};
struct PipelineTag {};
struct SamplerTag {};
struct CommandListTag {};

using BufferHandle = Handle<BufferTag>;
using TextureHandle = Handle<TextureTag>;
using PipelineHandle = Handle<PipelineTag>;
using SamplerHandle = Handle<SamplerTag>;
using CommandListHandle = Handle<CommandListTag>;

enum class RHIBackendKind : u8 {
    Null = 0,
    SDLGPU,
    Vulkan,
    Dx12,
    WebGL2,
};

enum class ResourceState : u8 {
    Undefined = 0,
    Common,
    RenderTarget,
    DepthWrite,
    ShaderResource,
    UnorderedAccess,
    CopySrc,
    CopyDst,
    Present,
};

enum class TextureFormat : u8 {
    RGBA8Unorm = 0,
    RGBA16Float,
    RGB10A2Unorm,
    D32Float,
    R32Uint,
    BGRA8Unorm,
    R8Unorm,
    R11G11B10Float,
    RGBA8UnormSrgb,
    BGRA8UnormSrgb,
    D24Unorm,
    R32Float,
};

[[nodiscard]] constexpr bool IsDepthTextureFormat(TextureFormat fmt) noexcept {
    return fmt == TextureFormat::D32Float || fmt == TextureFormat::D24Unorm;
}

[[nodiscard]] constexpr bool IsSrgbTextureFormat(TextureFormat fmt) noexcept {
    return fmt == TextureFormat::RGBA8UnormSrgb || fmt == TextureFormat::BGRA8UnormSrgb;
}

[[nodiscard]] constexpr bool NeedsShaderSrgbEncode(TextureFormat target_fmt) noexcept {
    switch (target_fmt) {
    case TextureFormat::RGBA8Unorm:
    case TextureFormat::BGRA8Unorm:
    case TextureFormat::RGB10A2Unorm:
        return true;
    case TextureFormat::RGBA8UnormSrgb:
    case TextureFormat::BGRA8UnormSrgb:
    case TextureFormat::RGBA16Float:
    case TextureFormat::R11G11B10Float:
    case TextureFormat::D32Float:
    case TextureFormat::D24Unorm:
    case TextureFormat::R32Uint:
    case TextureFormat::R32Float:
    case TextureFormat::R8Unorm:
        return false;
    }
    return true;
}

enum class LoadOp : u8 {
    Load = 0,
    Clear,
    DontCare,
};

enum class StoreOp : u8 {
    Store = 0,
    DontCare,
};

[[nodiscard]] constexpr bool ResolveAttachmentCycle(bool requested_cycle, LoadOp load_op, bool is_swapchain) noexcept {
    return requested_cycle && load_op != LoadOp::Load && !is_swapchain;
}

enum class SwapchainComposition : u8 {
    SDR = 0,
    SDRLinear,
    HDRExtendedLinear,
    HDR10ST2084,
};

enum class PresentMode : u8 {
    VSync = 0,
    Immediate,
    Mailbox,
};

enum class IndexFormat : u8 {
    Uint16 = 0,
    Uint32 = 1,
};

enum class BufferUsage : u8 {
    Vertex = 0,
    Index,
    Uniform,
    Indirect,
    StorageRead,
    StorageWrite,
};

enum class QueueKind : u8 {
    Graphics = 0,
    AsyncCompute = 1,
};

enum class VertexFormat : u8 {
    Float2 = 0,
    Float3,
    Float4,
};

enum class BlendState : u8 {
    Alpha = 0,
    Additive = 1,
    Subtractive = 2,
    QuarterAdditive = 3,
    PremultipliedAlpha = 4,
};

struct ScissorRect {
    i32 x = 0;
    i32 y = 0;
    u32 width = 0;
    u32 height = 0;
};

struct Viewport {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 width = 0.0f;
    f32 height = 0.0f;
    f32 min_depth = 0.0f;
    f32 max_depth = 1.0f;
};

enum class FeatureTier : u8 {
    Basic = 0,
    Standard,
    High,
    Ultra,
};

inline constexpr u32 kUltraMinFragmentSamplers = 16u;
inline constexpr u32 kSwiftShaderMaxTextureDim = 8192u;
inline constexpr u32 kDefaultMaxTextureDim = 16384u;

struct WindowHandle {
    void* native = nullptr;
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return native != nullptr; }
    [[nodiscard]] constexpr bool operator==(const WindowHandle&) const noexcept = default;
};

struct DeviceCapabilities {
    static constexpr u32 kShaderFormatSpirv = 1u << 0u;
    static constexpr u32 kShaderFormatDxil = 1u << 1u;
    static constexpr u32 kShaderFormatMsl = 1u << 2u;

    u32 max_fragment_samplers = 0;
    u32 max_vertex_uniform_slots = 0;
    u32 max_fragment_uniform_slots = 0;
    u32 max_uniform_slot_bytes = 0;
    u32 supported_shader_formats = 0;
    bool supports_instanced_draw = false;
    bool supports_negative_vertex_offset = false;
    bool supports_r8_textures = false;
    bool supports_hdr_float = false;
    bool supports_r11g11b10_float = false;
    bool supports_compute = false;
    bool supports_depth_mrt = false;
    bool supports_msaa_4x = false;
    bool is_constrained_backend = false;
    bool is_software_rasterizer = false;
    bool is_swiftshader = false;
    bool is_handheld_apu = false;
    bool is_low_power_igpu = false;
    u32 max_texture_dim = kDefaultMaxTextureDim;
    u32 api_major = 0;
    u32 api_minor = 0;
    bool supports_anisotropy = false;
    bool supports_depth_clamping = false;
    bool supports_clip_distance = false;
    bool supports_indirect_draw_first_instance = false;
    bool supports_async_compute = false;
    bool supports_d32_float = true;
    bool supports_d24_unorm = false;
    bool supports_sampled_depth = false;
    bool supports_r32_float = false;
    TextureFormat preferred_depth_format = TextureFormat::D32Float;
};

[[nodiscard]] constexpr u32 SelectShaderFormatMask(u32 device_formats, u32 available_formats) noexcept {
    const u32 common = device_formats & available_formats;
    if ((common & DeviceCapabilities::kShaderFormatSpirv) != 0u) return DeviceCapabilities::kShaderFormatSpirv;
    if ((common & DeviceCapabilities::kShaderFormatDxil) != 0u) return DeviceCapabilities::kShaderFormatDxil;
    if ((common & DeviceCapabilities::kShaderFormatMsl) != 0u) return DeviceCapabilities::kShaderFormatMsl;
    return 0u;
}

[[nodiscard]] constexpr StrView FeatureTierName(FeatureTier tier) noexcept {
    switch (tier) {
    case FeatureTier::Basic:
        return "basic";
    case FeatureTier::Standard:
        return "standard";
    case FeatureTier::High:
        return "high";
    case FeatureTier::Ultra:
        return "ultra";
    }
    return "basic";
}

[[nodiscard]] constexpr bool HasHdrTargetSupport(const DeviceCapabilities& caps) noexcept {
    return caps.supports_hdr_float || caps.supports_r11g11b10_float;
}

[[nodiscard]] constexpr TextureFormat SelectHdrTargetFormat(const DeviceCapabilities& caps,
                                                            bool needs_alpha = false) noexcept {
    if (!HasHdrTargetSupport(caps)) {
        return TextureFormat::RGBA8Unorm;
    }
    if (needs_alpha) {
        return caps.supports_hdr_float ? TextureFormat::RGBA16Float : TextureFormat::RGBA8Unorm;
    }
    if (caps.supports_r11g11b10_float &&
        (caps.is_handheld_apu || caps.is_low_power_igpu || caps.is_constrained_backend || !caps.supports_hdr_float)) {
        return TextureFormat::R11G11B10Float;
    }
    return caps.supports_hdr_float ? TextureFormat::RGBA16Float : TextureFormat::R11G11B10Float;
}

[[nodiscard]] constexpr FeatureTier ClassifyFeatureTier(const DeviceCapabilities& caps) noexcept {
    if (caps.is_constrained_backend || caps.is_software_rasterizer ||
        (!HasHdrTargetSupport(caps) && !caps.supports_compute && !caps.supports_depth_mrt)) {
        return FeatureTier::Basic;
    }
    if (caps.is_handheld_apu || caps.is_low_power_igpu) {
        return FeatureTier::Standard;
    }
    if (HasHdrTargetSupport(caps) && caps.supports_compute && caps.supports_depth_mrt) {
        if (caps.supports_msaa_4x && caps.max_fragment_samplers >= kUltraMinFragmentSamplers) {
            return FeatureTier::Ultra;
        }
        return FeatureTier::High;
    }
    return FeatureTier::Standard;
}

struct IndirectDispatchCommand {
    u32 group_count_x = 0;
    u32 group_count_y = 0;
    u32 group_count_z = 0;
};

struct FrameStats {
    u32 pass_count = 0;
    u32 draw_calls = 0;
    u32 dispatch_calls = 0;
    u32 barrier_count = 0;
    u64 frame_hash = 0;
    u32 compute_pass_count = 0;
    u32 indirect_dispatch_calls = 0;
    u32 async_compute_dispatches = 0;
    u32 async_queue_syncs = 0;
    u64 async_fence_value = 0;
};

struct UploadStats {
    u64 buffer_uploads = 0;
    u64 texture_uploads = 0;
    u64 uploads_skipped_dedup = 0;
    u64 staging_submits = 0;
    u64 bytes_uploaded = 0;
    u64 retained_staging_bytes = 0;
    u64 peak_staging_bytes = 0;
    u64 driver_managed_bytes = 0;
    u64 in_flight_staging_bytes = 0;
    u64 staging_wait_count = 0;
    u64 uploads_rejected = 0;
};

} // namespace rhi
