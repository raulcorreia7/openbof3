// Deterministic headless CI test seam ONLY (null RHI backend).
// Does NOT execute Vulkan/DX12/RTX hardware GPU work.
#include "internal.hpp"

namespace rhi {

Device::Device() : m_impl(std::make_unique<Impl>()) {}

Device::~Device() = default;

RHIBackendKind Device::Backend() noexcept {
    return RHIBackendKind::Null;
}

DeviceCapabilities Device::Capabilities() noexcept {
    return DeviceCapabilities{detail::kNullMaxFragmentSamplers,
                              detail::kNullMaxUniformSlots,
                              detail::kNullMaxUniformSlots,
                              detail::kNullMaxUniformBytes,
                              true,
                              true,
                              true,
                              true,
                              false,
                              false,
                              false,
                              false};
}

StrView Device::DriverName() const noexcept {
    return m_impl != nullptr ? "null" : "unavailable";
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
    (void)m_impl;
    return TextureFormat::RGBA8Unorm;
}

bool Device::AcquireSwapchainTexture(CommandListHandle /*cmd*/, void* /*sdl_window*/, TextureHandle& out_tex,
                                     u32& out_w, u32& out_h) {
    (void)m_impl;
    out_tex = TextureHandle{};
    out_w = 0;
    out_h = 0;
    return false;
}

} // namespace rhi
