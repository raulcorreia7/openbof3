#include "video_adapter.hpp"

#include <bof3/types.hpp>

#include "base/bits.h"

#include <span>

namespace bof3::transition {
namespace {
static_assert(video::native_bytes == psx::kCanonicalVramBytes);
constexpr u32 kCoordBits = 11U;
} // namespace

f32 VideoAdapter::aspect() const {
    const auto horizontal = m_gpu.disp_horiz > 0 ? static_cast<f32>(m_gpu.disp_horiz) : 256.f;
    const auto vertical = m_vertical > 0 ? static_cast<f32>(m_vertical) : 240.f;
    return (4.f / 3.f) * (horizontal / 280.f) * (240.f / vertical);
}

bool VideoAdapter::rgba(std::span<u8> pixels) const {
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

void VideoAdapter::SetTextureWindow(u32 mx, u32 my, u32 ox, u32 oy) {
    m_gpu.SetTextureWindow(mx, my, ox, oy);
    apply_registers();
}

void VideoAdapter::SetAreaStart(i32 x, i32 y) {
    m_gpu.area_start_x = x;
    m_gpu.area_start_y = y;
    apply_registers();
}

void VideoAdapter::SetAreaEnd(i32 x, i32 y) {
    m_gpu.area_end_x = x;
    m_gpu.area_end_y = y;
    apply_registers();
}

void VideoAdapter::SetOffset(i32 x, i32 y) {
    m_gpu.draw_offset_x = core::SignExtend<kCoordBits>(static_cast<u32>(x));
    m_gpu.draw_offset_y = core::SignExtend<kCoordBits>(static_cast<u32>(y));
    apply_registers();
}

void VideoAdapter::SetMask(i32 set, i32 check) {
    m_gpu.set_mask = set != 0;
    m_gpu.check_mask = check != 0;
    apply_registers();
}

void VideoAdapter::ClearImage(const psx::VideoRect& rect, u8 r, u8 g, u8 b) {
    surface.clear({rect.x, rect.y, rect.w, rect.h}, r, g, b);
}

void VideoAdapter::LoadImage(const psx::VideoRect& rect, const u32* pixels) {
    if (!pixels || rect.w <= 0 || rect.h <= 0 || rect.w > video::width || rect.h > video::height) {
        return;
    }
    const auto bytes = static_cast<usize>(rect.w) * static_cast<usize>(rect.h) * sizeof(u16);
    (void)surface.upload({rect.x, rect.y, rect.w, rect.h},
                         std::span<const u8>(reinterpret_cast<const u8*>(pixels), bytes));
}

void VideoAdapter::StoreImage(const psx::VideoRect& rect, u32* pixels) {
    if (!pixels || rect.w <= 0 || rect.h <= 0 || rect.w > video::width || rect.h > video::height) {
        return;
    }
    const auto bytes = static_cast<usize>(rect.w) * static_cast<usize>(rect.h) * sizeof(u16);
    (void)surface.read({rect.x, rect.y, rect.w, rect.h}, std::span<u8>(reinterpret_cast<u8*>(pixels), bytes));
}

void VideoAdapter::MoveImage(const psx::VideoRect& rect, u32 x, u32 y) {
    surface.move({rect.x, rect.y, rect.w, rect.h}, x, y);
}

i32 VideoAdapter::PushPrim(const u32* packets, i32 count) {
    if (packets == nullptr || count <= 0) {
        return 0;
    }
    const auto consumed = surface.draw(std::span<const u32>(packets, static_cast<usize>(count)));
    m_gpu.cur_tpage = surface.page();
    return static_cast<i32>(consumed);
}

bool VideoAdapter::CaptureSnapshot(std::vector<u8>& vram_out, std::vector<u8>& gpu_out) {
    if (!m_gpu.Encode(gpu_out)) {
        return false;
    }
    vram_out.resize(psx::kCanonicalVramBytes);
    return surface.read({0, 0, bof3::video::width, bof3::video::height},
                        std::span<u8>(vram_out.data(), vram_out.size()));
}

bool VideoAdapter::ValidateSnapshot(std::span<const u8> vram_in, std::span<const u8> gpu_in) const noexcept {
    return psx::GpuRegisters::Decode(vram_in, gpu_in).has_value();
}

bool VideoAdapter::RestoreSnapshot(std::span<const u8> vram_in, std::span<const u8> gpu_in) {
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
