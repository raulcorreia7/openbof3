// SDL_GPU swapchain configuration and texture acquisition.
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <bit>

namespace rhi {

using namespace detail;

namespace {

[[nodiscard]] TextureFormat from_sdl_texture_format(SDL_GPUTextureFormat fmt) noexcept {
    switch (fmt) {
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB:
        return TextureFormat::BGRA8Unorm;
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT:
        return TextureFormat::RGBA16Float;
    case SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM:
        return TextureFormat::RGB10A2Unorm;
    case SDL_GPU_TEXTUREFORMAT_D32_FLOAT:
        return TextureFormat::D32Float;
    case SDL_GPU_TEXTUREFORMAT_R32_UINT:
        return TextureFormat::R32Uint;
    case SDL_GPU_TEXTUREFORMAT_R8_UNORM:
        return TextureFormat::R8Unorm;
    default:
        return TextureFormat::RGBA8Unorm;
    }
}

[[nodiscard]] SDL_GPUSwapchainComposition to_sdl_swapchain_composition(SwapchainComposition comp) noexcept {
    switch (comp) {
    case SwapchainComposition::SDR:
        return SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
    case SwapchainComposition::SDRLinear:
        return SDL_GPU_SWAPCHAINCOMPOSITION_SDR_LINEAR;
    case SwapchainComposition::HDRExtendedLinear:
        return SDL_GPU_SWAPCHAINCOMPOSITION_HDR_EXTENDED_LINEAR;
    case SwapchainComposition::HDR10ST2084:
        return SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084;
    }
    return SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
}

[[nodiscard]] SDL_GPUPresentMode to_sdl_present_mode(PresentMode mode) noexcept {
    switch (mode) {
    case PresentMode::VSync:
        return SDL_GPU_PRESENTMODE_VSYNC;
    case PresentMode::Immediate:
        return SDL_GPU_PRESENTMODE_IMMEDIATE;
    case PresentMode::Mailbox:
        return SDL_GPU_PRESENTMODE_MAILBOX;
    }
    return SDL_GPU_PRESENTMODE_VSYNC;
}

[[nodiscard]] uptr window_key(void* sdl_window) noexcept {
    return std::bit_cast<uptr>(sdl_window);
}

} // namespace

bool Device::claim_window(void* sdl_window) {
    if (impl_->gpu == nullptr || sdl_window == nullptr) return false;
    if (!SDL_ClaimWindowForGPUDevice(impl_->gpu, static_cast<SDL_Window*>(sdl_window))) return false;
    impl_->window_compositions[window_key(sdl_window)] = SwapchainComposition::SDR;
    return true;
}

void Device::release_window(void* sdl_window) {
    if (impl_->gpu == nullptr || sdl_window == nullptr) return;
    impl_->window_compositions.erase(window_key(sdl_window));
    SDL_ReleaseWindowFromGPUDevice(impl_->gpu, static_cast<SDL_Window*>(sdl_window));
}

bool Device::supports_swapchain_composition(void* sdl_window, SwapchainComposition composition) const noexcept {
    if (impl_->gpu == nullptr || sdl_window == nullptr) return false;
    return SDL_WindowSupportsGPUSwapchainComposition(impl_->gpu, static_cast<SDL_Window*>(sdl_window),
                                                     to_sdl_swapchain_composition(composition));
}

bool Device::configure_swapchain(void* sdl_window, SwapchainComposition preferred, PresentMode present) {
    if (impl_->gpu == nullptr || sdl_window == nullptr) return false;
    auto* win = static_cast<SDL_Window*>(sdl_window);
    SwapchainComposition selected_comp = SwapchainComposition::SDR;
    if (SDL_WindowSupportsGPUSwapchainComposition(impl_->gpu, win, to_sdl_swapchain_composition(preferred))) {
        selected_comp = preferred;
    }
    PresentMode selected_present = PresentMode::VSync;
    if (SDL_WindowSupportsGPUPresentMode(impl_->gpu, win, to_sdl_present_mode(present))) {
        selected_present = present;
    }
    if (!SDL_SetGPUSwapchainParameters(impl_->gpu, win, to_sdl_swapchain_composition(selected_comp),
                                       to_sdl_present_mode(selected_present))) {
        if (selected_comp == SwapchainComposition::SDR && selected_present == PresentMode::VSync) return false;
        selected_comp = SwapchainComposition::SDR;
        if (!SDL_SetGPUSwapchainParameters(impl_->gpu, win, SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
                                           SDL_GPU_PRESENTMODE_VSYNC)) {
            return false;
        }
    }
    impl_->window_compositions[window_key(sdl_window)] = selected_comp;
    return true;
}

SwapchainComposition Device::swapchain_composition(void* sdl_window) const noexcept {
    if (impl_ == nullptr || sdl_window == nullptr) return SwapchainComposition::SDR;
    if (const auto it = impl_->window_compositions.find(window_key(sdl_window));
        it != impl_->window_compositions.end()) {
        return it->second;
    }
    return SwapchainComposition::SDR;
}

TextureFormat Device::swapchain_format(void* sdl_window) const noexcept {
    if (impl_->gpu == nullptr || sdl_window == nullptr) return TextureFormat::RGBA8Unorm;
    return from_sdl_texture_format(SDL_GetGPUSwapchainTextureFormat(impl_->gpu, static_cast<SDL_Window*>(sdl_window)));
}

bool Device::acquire_swapchain_texture(CommandListHandle cmd, void* sdl_window, TextureHandle& out_tex, u32& out_w,
                                       u32& out_h) {
    out_tex = TextureHandle{};
    out_w = 0;
    out_h = 0;
    if (impl_->gpu == nullptr || sdl_window == nullptr) return false;
    auto* cl = impl_->cmd_lists.get(core::PoolArena<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return false;
    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(impl_->gpu);
        if (cl->cmd_buf == nullptr) return false;
    }

    SDL_GPUTexture* swap_tex = nullptr;
    Uint32 w = 0;
    Uint32 h = 0;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(cl->cmd_buf, static_cast<SDL_Window*>(sdl_window), &swap_tex, &w, &h)) {
        return false;
    }
    // A minimized window can acquire successfully without a texture.
    if (swap_tex == nullptr || w == 0u || h == 0u) return true;

    TextureDesc desc{};
    desc.width = w;
    desc.height = h;
    desc.format = swapchain_format(sdl_window);
    desc.sampled = false;
    desc.debug_name = "swapchain";
    const auto raw = impl_->textures.create(TextureRecord{desc, ResourceState::RenderTarget, swap_tex, false, 0u});
    out_tex = TextureHandle{raw.index, raw.generation};
    out_w = w;
    out_h = h;
    cl->transient_swapchain_handles.push_back(out_tex);
    return true;
}

} // namespace rhi
