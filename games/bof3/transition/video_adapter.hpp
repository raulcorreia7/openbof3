#pragma once

#include <bof3/types.hpp>
#include <bof3/video/surface.hpp>

#include "console/gpu/video.h"

#include <span>
#include <vector>

namespace bof3::transition {

class VideoAdapter final : public psx::IVideo {
public:
    VideoAdapter() { HardReset(); }

    bof3::video::Surface surface{};

    f32 aspect() const;
    u32 display_scale() const { return surface.scale(display_format()); }
    bool rgba(std::span<u8> pixels) const;

    void Reset() override;
    void HardReset() override;

    void DisplayEnable(bool on) override { m_gpu.disp_on = on; }

    void DisplayArea(u32 x, u32 y) override {
        m_gpu.disp_x = static_cast<i32>(x) & (bof3::video::width - 1);
        m_gpu.disp_y = static_cast<i32>(y) & (bof3::video::height - 1);
    }

    void DisplayHorizontalRange(u32 start, u32 end) override { m_gpu.SetHorizontalRange(start, end); }

    void DisplayVerticalRange(u32 start, u32 end) override {
        m_vertical = end > start ? static_cast<i32>(end - start) : psx::GpuRegisters::kDefaultHeight;
    }

    void SetDisplayMode(const psx::VideoDisplayMode& mode) override { m_gpu.SetDisplayMode(mode); }
    void SetTexpageMode(const psx::VideoTexpageMode& mode) override;
    void SetTextureWindow(u32 mx, u32 my, u32 ox, u32 oy) override;
    void SetAreaStart(i32 x, i32 y) override;
    void SetAreaEnd(i32 x, i32 y) override;
    void SetOffset(i32 x, i32 y) override;
    void SetMask(i32 set, i32 check) override;

    void ClearImage(const psx::VideoRect& rect, u8 r, u8 g, u8 b) override;
    void LoadImage(const psx::VideoRect& rect, const u32* pixels) override;
    void StoreImage(const psx::VideoRect& rect, u32* pixels) override;
    void MoveImage(const psx::VideoRect& rect, u32 x, u32 y) override;
    i32 PushPrim(const u32* packets, i32 count) override;

    void FlushBuffer() override {}
    i32 ExequeSync() override { return 0; }

    [[nodiscard]] psx::FrameInfo GetFrameInfo() const override { return m_gpu.Frame(); }

    bool CaptureSnapshot(std::vector<u8>& vram_out, std::vector<u8>& gpu_out) override;
    [[nodiscard]] bool ValidateSnapshot(std::span<const u8> vram_in,
                                        std::span<const u8> gpu_in) const noexcept override;
    bool RestoreSnapshot(std::span<const u8> vram_in, std::span<const u8> gpu_in) override;

private:
    [[nodiscard]] video::DisplayFormat display_format() const noexcept {
        return m_gpu.display_rgb24 ? video::DisplayFormat::Rgb24 : video::DisplayFormat::Rgb555;
    }
    void apply_registers() noexcept;

    psx::GpuRegisters m_gpu{};
    i32 m_vertical = psx::GpuRegisters::kDefaultHeight;
};

} // namespace bof3::transition
