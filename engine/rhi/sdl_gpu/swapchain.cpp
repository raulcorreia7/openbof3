// SDL_GPU swapchain configuration and texture acquisition.
#include <engine/rhi/rhi.hpp>

#include "internal.hpp"

#include <bit>

namespace rhi {

using namespace internal;

namespace {

[[nodiscard]] TextureFormat FromSdlTextureFormat(SDL_GPUTextureFormat fmt) noexcept {
    switch (fmt) {
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM:
        return TextureFormat::RGBA8Unorm;
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB:
        return TextureFormat::RGBA8UnormSrgb;
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM:
        return TextureFormat::BGRA8Unorm;
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB:
        return TextureFormat::BGRA8UnormSrgb;
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT:
        return TextureFormat::RGBA16Float;
    case SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM:
        return TextureFormat::RGB10A2Unorm;
    case SDL_GPU_TEXTUREFORMAT_D32_FLOAT:
        return TextureFormat::D32Float;
    case SDL_GPU_TEXTUREFORMAT_D24_UNORM:
        return TextureFormat::D24Unorm;
    case SDL_GPU_TEXTUREFORMAT_R32_UINT:
        return TextureFormat::R32Uint;
    case SDL_GPU_TEXTUREFORMAT_R8_UNORM:
        return TextureFormat::R8Unorm;
    case SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT:
        return TextureFormat::R11G11B10Float;
    default:
        return TextureFormat::RGBA8Unorm;
    }
}

[[nodiscard]] SDL_GPUSwapchainComposition ToSdlSwapchainComposition(SwapchainComposition comp) noexcept {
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

[[nodiscard]] SDL_GPUPresentMode ToSdlPresentMode(PresentMode mode) noexcept {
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

[[nodiscard]] uptr WindowKey(void* sdl_window) noexcept {
    return std::bit_cast<uptr>(sdl_window);
}

} // namespace

bool Device::ClaimWindow(void* sdl_window) {
    if (m_impl->gpu == nullptr || sdl_window == nullptr) return false;
    if (!SDL_ClaimWindowForGPUDevice(m_impl->gpu, static_cast<SDL_Window*>(sdl_window))) return false;
    m_impl->window_compositions[WindowKey(sdl_window)] = SwapchainComposition::SDR;
    return true;
}

void Device::ReleaseWindow(void* sdl_window) {
    if (m_impl->gpu == nullptr || sdl_window == nullptr) return;
    m_impl->window_compositions.erase(WindowKey(sdl_window));
    SDL_ReleaseWindowFromGPUDevice(m_impl->gpu, static_cast<SDL_Window*>(sdl_window));
}

bool Device::SupportsSwapchainComposition(void* sdl_window, SwapchainComposition composition) const noexcept {
    if (m_impl->gpu == nullptr || sdl_window == nullptr) return false;
    return SDL_WindowSupportsGPUSwapchainComposition(m_impl->gpu, static_cast<SDL_Window*>(sdl_window),
                                                     ToSdlSwapchainComposition(composition));
}

bool Device::ConfigureSwapchain(void* sdl_window, SwapchainComposition preferred, PresentMode present) {
    if (m_impl->gpu == nullptr || sdl_window == nullptr) return false;
    auto* win = static_cast<SDL_Window*>(sdl_window);
    SwapchainComposition selected_comp = SwapchainComposition::SDR;
    if (SDL_WindowSupportsGPUSwapchainComposition(m_impl->gpu, win, ToSdlSwapchainComposition(preferred))) {
        selected_comp = preferred;
    }
    PresentMode selected_present = PresentMode::VSync;
    if (SDL_WindowSupportsGPUPresentMode(m_impl->gpu, win, ToSdlPresentMode(present))) {
        selected_present = present;
    }
    if (!SDL_SetGPUSwapchainParameters(m_impl->gpu, win, ToSdlSwapchainComposition(selected_comp),
                                       ToSdlPresentMode(selected_present))) {
        if (selected_comp == SwapchainComposition::SDR && selected_present == PresentMode::VSync) return false;
        selected_comp = SwapchainComposition::SDR;
        if (!SDL_SetGPUSwapchainParameters(m_impl->gpu, win, SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
                                           SDL_GPU_PRESENTMODE_VSYNC)) {
            return false;
        }
    }
    m_impl->window_compositions[WindowKey(sdl_window)] = selected_comp;
    return true;
}

SwapchainComposition Device::GetSwapchainComposition(void* sdl_window) const noexcept {
    if (m_impl == nullptr || sdl_window == nullptr) return SwapchainComposition::SDR;
    if (const auto it = m_impl->window_compositions.find(WindowKey(sdl_window));
        it != m_impl->window_compositions.end()) {
        return it->second;
    }
    return SwapchainComposition::SDR;
}

TextureFormat Device::SwapchainFormat(void* sdl_window) const noexcept {
    if (m_impl->gpu == nullptr || sdl_window == nullptr) return TextureFormat::RGBA8Unorm;
    return FromSdlTextureFormat(SDL_GetGPUSwapchainTextureFormat(m_impl->gpu, static_cast<SDL_Window*>(sdl_window)));
}

bool Device::AcquireSwapchainTexture(CommandListHandle cmd, void* sdl_window, TextureHandle& out_tex, u32& out_w,
                                     u32& out_h) {
    out_tex = TextureHandle{};
    out_w = 0;
    out_h = 0;
    if (m_impl->gpu == nullptr || sdl_window == nullptr) return false;
    auto* cl = m_impl->cmd_lists.get(internal::ResourcePool<CommandListRecord>::HandleType{cmd.index, cmd.generation});
    if (cl == nullptr) return false;
    if (cl->cmd_buf == nullptr) {
        cl->cmd_buf = SDL_AcquireGPUCommandBuffer(m_impl->gpu);
        if (cl->cmd_buf == nullptr) return false;
    }

    SDL_GPUTexture* swap_tex = nullptr;
    Uint32 w = 0;
    Uint32 h = 0;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(cl->cmd_buf, static_cast<SDL_Window*>(sdl_window), &swap_tex, &w, &h)) {
        return false;
    }
    // A minimized or occluded window can acquire cleanly with a null texture; still submit CB.
    if (swap_tex == nullptr || w == 0u || h == 0u) return true;

    cl->acquired_swapchain = true;
    TextureDesc desc{};
    desc.width = w;
    desc.height = h;
    desc.format = SwapchainFormat(sdl_window);
    desc.render_target = true;
    desc.sampled = false;
    desc.debug_name = "swapchain";
    TextureRecord rec{desc, ResourceState::RenderTarget, swap_tex, false, 0u};
    rec.is_swapchain = true;
    const auto raw = m_impl->textures.Create(std::move(rec));
    out_tex = TextureHandle{raw.index, raw.generation};
    out_w = w;
    out_h = h;
    cl->transient_swapchain_handles.push_back(out_tex);
    return true;
}

} // namespace rhi
