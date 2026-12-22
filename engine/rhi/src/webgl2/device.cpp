// Emscripten WebGL2 Render Hardware Interface (RHI) backend.
// Uses real WebGL2 when a browser #canvas is present and degrades cleanly to
// deterministic state tracking when running headless under Node.js.
#include "internal.hpp"

namespace rhi {

Device::Device() : impl_(std::make_unique<Impl>()) {}

Device::~Device() = default;

RHIBackendKind Device::backend() noexcept {
    return RHIBackendKind::WebGL2;
}

DeviceCapabilities Device::capabilities() noexcept {
    return DeviceCapabilities{detail::kWebGL2MaxFragmentSamplers,
                              detail::kWebGL2MaxUniformSlots,
                              detail::kWebGL2MaxUniformSlots,
                              detail::kWebGL2MaxUniformBytes,
                              true,
                              false,
                              true};
}

StrView Device::driver_name() const noexcept {
    if (impl_ == nullptr) return "unavailable";
    return impl_->has_gl ? "webgl2" : "webgl2-headless";
}

bool Device::is_ready() const noexcept {
    return impl_ != nullptr;
}

bool Device::supports_ray_queries() const noexcept {
    return impl_->ray_queries_supported;
}

void Device::set_ray_query_support(bool supported) noexcept {
    impl_->ray_queries_supported = supported;
}

u32 Device::bind_texture_bindless(TextureHandle h) {
    const u32 slot = static_cast<u32>(impl_->bindless_table.size());
    impl_->bindless_table.push_back(h.packed());
    return slot;
}

u32 Device::bind_buffer_bindless(BufferHandle h) {
    const u32 slot = static_cast<u32>(impl_->bindless_table.size());
    impl_->bindless_table.push_back(h.packed());
    return slot;
}

usize Device::bindless_slot_count() const noexcept {
    return impl_->bindless_table.size();
}

bool Device::claim_window(void* /*sdl_window*/) {
    return impl_ != nullptr;
}

void Device::release_window(void* /*sdl_window*/) {
    (void)impl_;
}

bool Device::supports_swapchain_composition(void* /*sdl_window*/, SwapchainComposition composition) const noexcept {
    return impl_ != nullptr && composition == SwapchainComposition::SDR;
}

bool Device::configure_swapchain(void* /*sdl_window*/, SwapchainComposition preferred, PresentMode present) {
    (void)preferred;
    (void)present;
    return impl_ != nullptr;
}

SwapchainComposition Device::swapchain_composition(void* /*sdl_window*/) const noexcept {
    (void)impl_;
    return SwapchainComposition::SDR;
}

TextureFormat Device::swapchain_format(void* /*sdl_window*/) const noexcept {
    return TextureFormat::RGBA8Unorm;
}

bool Device::acquire_swapchain_texture(CommandListHandle /*cmd*/, void* /*sdl_window*/, TextureHandle& out_tex,
                                       u32& out_w, u32& out_h) {
    out_tex = TextureHandle{};
    out_w = 0;
    out_h = 0;
    return false;
}

} // namespace rhi
