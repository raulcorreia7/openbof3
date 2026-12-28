// Emscripten WebGL2 Render Hardware Interface (RHI) backend.
// Uses real WebGL2 when a browser #canvas is present and degrades cleanly to
// deterministic state tracking when running headless under Node.js.
#include "internal.hpp"

namespace rhi {

Device::Device() : m_impl(std::make_unique<Impl>()) {
    m_impl->cached_caps = Capabilities();
}

Device::~Device() = default;

void Device::ConfigureDevicePreferences(StrView /*driver*/, bool /*debug_mode*/) noexcept {}

RHIBackendKind Device::Backend() noexcept {
    return RHIBackendKind::WebGL2;
}

DeviceCapabilities Device::Capabilities() noexcept {
    DeviceCapabilities caps{};
    caps.max_fragment_samplers = internal::kWebGL2MaxFragmentSamplers;
    caps.max_vertex_uniform_slots = internal::kWebGL2MaxUniformSlots;
    caps.max_fragment_uniform_slots = internal::kWebGL2MaxUniformSlots;
    caps.max_uniform_slot_bytes = internal::kWebGL2MaxUniformBytes;
    caps.supports_instanced_draw = true;
    caps.supports_negative_vertex_offset = false;
    caps.supports_r8_textures = true;
    caps.supports_hdr_float = false;
    caps.supports_r11g11b10_float = false;
    caps.supports_compute = false;
    caps.supports_depth_mrt = false;
    caps.supports_msaa_4x = false;
    caps.is_constrained_backend = true;
    caps.supports_async_compute = false;
    caps.supports_d32_float = false;
    caps.supports_d24_unorm = true;
    caps.preferred_depth_format = TextureFormat::D24Unorm;
    return caps;
}

const DeviceCapabilities& Device::CachedCapabilities() const noexcept {
    return m_impl->cached_caps;
}

StrView Device::DriverName() const noexcept {
    if (m_impl == nullptr) return "unavailable";
    return m_impl->has_gl ? "webgl2" : "webgl2-headless";
}

bool Device::IsReady() const noexcept {
    return m_impl != nullptr;
}

bool Device::SupportsRayQueries() const noexcept {
    return m_impl->ray_queries_supported;
}

void Device::SetRayQuerySupport(bool supported) noexcept {
    m_impl->ray_queries_supported = supported;
}

u32 Device::BindTextureBindless(TextureHandle h) {
    const u32 slot = static_cast<u32>(m_impl->bindless_table.size());
    m_impl->bindless_table.push_back(h.Packed());
    return slot;
}

u32 Device::BindBufferBindless(BufferHandle h) {
    const u32 slot = static_cast<u32>(m_impl->bindless_table.size());
    m_impl->bindless_table.push_back(h.Packed());
    return slot;
}

usize Device::BindlessSlotCount() const noexcept {
    return m_impl->bindless_table.size();
}

bool Device::ClaimWindow(void* /*sdl_window*/) {
    return m_impl != nullptr;
}

void Device::ReleaseWindow(void* /*sdl_window*/) {
    (void)m_impl;
}

bool Device::SupportsSwapchainComposition(void* /*sdl_window*/, SwapchainComposition composition) const noexcept {
    return m_impl != nullptr && composition == SwapchainComposition::SDR;
}

bool Device::ConfigureSwapchain(void* /*sdl_window*/, SwapchainComposition preferred, PresentMode present) {
    (void)preferred;
    (void)present;
    return m_impl != nullptr;
}

SwapchainComposition Device::GetSwapchainComposition(void* /*sdl_window*/) const noexcept {
    (void)m_impl;
    return SwapchainComposition::SDR;
}

TextureFormat Device::SwapchainFormat(void* /*sdl_window*/) const noexcept {
    return TextureFormat::RGBA8Unorm;
}

bool Device::AcquireSwapchainTexture(CommandListHandle /*cmd*/, void* /*sdl_window*/, TextureHandle& out_tex,
                                     u32& out_w, u32& out_h) {
    out_tex = TextureHandle{};
    out_w = 0;
    out_h = 0;
    return false;
}

} // namespace rhi
