#include "video_adapter.hpp"

#include "base/bits.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace bof3::transition {
namespace {
static_assert(video::native_bytes == psx::kCanonicalVramBytes);
constexpr unsigned kCoordBits = 11U;
} // namespace

float VideoAdapter::aspect() const {
    const auto horizontal = m_gpu.disp_horiz > 0 ? static_cast<float>(m_gpu.disp_horiz) : 256.f;
    const auto vertical = m_vertical > 0 ? static_cast<float>(m_vertical) : 240.f;
    return (4.f / 3.f) * (horizontal / 280.f) * (240.f / vertical);
}

bool VideoAdapter::rgba(std::span<std::uint8_t> pixels) const {
    return surface.render({.area = {m_gpu.disp_x, m_gpu.disp_y, m_gpu.disp_w, m_gpu.disp_h},
                           .format = display_format(),
                           .enabled = m_gpu.disp_on},
                          pixels);
}

void VideoAdapter::Reset() {
    SetTexpageMode({});
    SetTextureWindow(0, 0, 0, 0);
    SetMask(0, 0);
}

void VideoAdapter::HardReset() {
    surface.reset();
    m_gpu = psx::GpuRegisters{.disp_w = psx::kRetailViewportWidth};
    m_vertical = psx::GpuRegisters::kDefaultHeight;
    Reset();
}

void VideoAdapter::SetTexpageMode(const psx::VideoTexpageMode& mode) {
    m_gpu.SetTexpageMode(mode);
    apply_registers();
}

void VideoAdapter::SetTextureWindow(unsigned mx, unsigned my, unsigned ox, unsigned oy) {
    m_gpu.SetTextureWindow(mx, my, ox, oy);
    apply_registers();
}

void VideoAdapter::SetAreaStart(int x, int y) {
    m_gpu.area_start_x = x;
    m_gpu.area_start_y = y;
    apply_registers();
}

void VideoAdapter::SetAreaEnd(int x, int y) {
    m_gpu.area_end_x = x;
    m_gpu.area_end_y = y;
    apply_registers();
}

void VideoAdapter::SetOffset(int x, int y) {
    m_gpu.draw_offset_x = core::SignExtend<kCoordBits>(static_cast<std::uint32_t>(x));
    m_gpu.draw_offset_y = core::SignExtend<kCoordBits>(static_cast<std::uint32_t>(y));
    apply_registers();
}

void VideoAdapter::SetMask(int set, int check) {
    m_gpu.set_mask = set != 0;
    m_gpu.check_mask = check != 0;
    apply_registers();
}

void VideoAdapter::ClearImage(const psx::VideoRect& rect, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    surface.clear({rect.x, rect.y, rect.w, rect.h}, r, g, b);
}

void VideoAdapter::LoadImage(const psx::VideoRect& rect, const std::uint32_t* pixels) {
    if (!pixels || rect.w <= 0 || rect.h <= 0 || rect.w > video::width || rect.h > video::height) {
        return;
    }
    const auto bytes = static_cast<std::size_t>(rect.w) * static_cast<std::size_t>(rect.h) * sizeof(std::uint16_t);
    (void)surface.upload({rect.x, rect.y, rect.w, rect.h},
                         std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(pixels), bytes));
}

void VideoAdapter::StoreImage(const psx::VideoRect& rect, std::uint32_t* pixels) {
    if (!pixels || rect.w <= 0 || rect.h <= 0 || rect.w > video::width || rect.h > video::height) {
        return;
    }
    const auto bytes = static_cast<std::size_t>(rect.w) * static_cast<std::size_t>(rect.h) * sizeof(std::uint16_t);
    (void)surface.read({rect.x, rect.y, rect.w, rect.h},
                       std::span<std::uint8_t>(reinterpret_cast<std::uint8_t*>(pixels), bytes));
}

void VideoAdapter::MoveImage(const psx::VideoRect& rect, unsigned x, unsigned y) {
    surface.move({rect.x, rect.y, rect.w, rect.h}, x, y);
}

int VideoAdapter::PushPrim(const std::uint32_t* packets, int count) {
    if (packets == nullptr || count <= 0) {
        return 0;
    }
    const auto consumed = surface.draw(std::span<const std::uint32_t>(packets, static_cast<std::size_t>(count)));
    m_gpu.cur_tpage = surface.page();
    return static_cast<int>(consumed);
}

bool VideoAdapter::CaptureSnapshot(std::vector<std::uint8_t>& vram_out, std::vector<std::uint8_t>& gpu_out) {
    if (!m_gpu.Encode(gpu_out)) {
        return false;
    }
    vram_out.resize(psx::kCanonicalVramBytes);
    return surface.read({0, 0, bof3::video::width, bof3::video::height},
                        std::span<std::uint8_t>(vram_out.data(), vram_out.size()));
}

bool VideoAdapter::ValidateSnapshot(std::span<const std::uint8_t> vram_in,
                                    std::span<const std::uint8_t> gpu_in) const noexcept {
    return psx::GpuRegisters::Decode(vram_in, gpu_in).has_value();
}

bool VideoAdapter::RestoreSnapshot(std::span<const std::uint8_t> vram_in, std::span<const std::uint8_t> gpu_in) {
    const auto registers = psx::GpuRegisters::Decode(vram_in, gpu_in);
    if (!registers) {
        return false;
    }
    if (!surface.restore(vram_in)) {
        return false;
    }
    m_gpu = *registers;
    apply_registers();
    return true;
}

void VideoAdapter::apply_registers() noexcept {
    surface.configure({.left = m_gpu.area_start_x,
                       .top = m_gpu.area_start_y,
                       .right = m_gpu.area_end_x,
                       .bottom = m_gpu.area_end_y,
                       .offset_x = m_gpu.draw_offset_x,
                       .offset_y = m_gpu.draw_offset_y,
                       .window = m_gpu.cur_twin,
                       .page = m_gpu.cur_tpage,
                       .flip_x = m_gpu.tex_flip_x,
                       .flip_y = m_gpu.tex_flip_y,
                       .dither = m_gpu.dither_flag,
                       .set_mask = m_gpu.set_mask,
                       .check_mask = m_gpu.check_mask});
}

} // namespace bof3::transition
