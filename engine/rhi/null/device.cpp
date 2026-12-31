// Deterministic headless CI test seam ONLY (null RHI backend).
// Does NOT execute Vulkan/DX12/RTX hardware GPU work.
#include "../common/software_state.hpp"

namespace rhi::internal {

namespace {

[[nodiscard]] DeviceCapabilities NullCapabilities() noexcept {
    DeviceCapabilities caps{};
    caps.max_fragment_samplers = kSoftwareMaxFragmentSamplers;
    caps.max_vertex_uniform_slots = kSoftwareMaxUniformSlots;
    caps.max_fragment_uniform_slots = kSoftwareMaxUniformSlots;
    caps.max_uniform_slot_bytes = kSoftwareMaxUniformBytes;
    caps.supports_instanced_draw = true;
    caps.supports_negative_vertex_offset = true;
    caps.supports_r8_textures = true;
    caps.supports_hdr_float = true;
    caps.supports_r11g11b10_float = true;
    caps.supports_compute = false;
    caps.supports_depth_mrt = false;
    caps.supports_msaa_4x = false;
    caps.is_constrained_backend = false;
    caps.supports_async_compute = false;
    caps.supports_d32_float = true;
    caps.supports_d24_unorm = true;
    caps.supports_sampled_depth = true;
    caps.supports_r32_float = true;
    caps.preferred_depth_format = TextureFormat::D32Float;
    return caps;
}

[[nodiscard]] StrView NullDriverName(const SoftwareDeviceState&) noexcept {
    return "null";
}

} // namespace

const SoftwareBackendHooks& GetSoftwareBackendHooks() noexcept {
    static constexpr SoftwareBackendHooks kHooks{
        .backend = RHIBackendKind::Null,
        .capabilities = &NullCapabilities,
        .driver_name = &NullDriverName,
    };
    return kHooks;
}

} // namespace rhi::internal
