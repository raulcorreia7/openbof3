#pragma once

#include <bof3/video/surface.hpp>

#include "console/gpu/video.h"

#include <cstdint>
#include <span>
#include <vector>

namespace bof3::transition {

class VideoAdapter final : public psx::IVideo {
public:
    VideoAdapter() { HardReset(); }

    bof3::video::Surface surface{};

    float aspect() const;
    unsigned display_scale() const { return surface.scale(display_format()); }
    bool rgba(std::span<std::uint8_t> pixels) const;

    void Reset() override;
    void HardReset() override;

    void DisplayEnable(bool on) override { m_gpu.disp_on = on; }

    void DisplayArea(unsigned x, unsigned y) override {
        m_gpu.disp_x = static_cast<int>(x) & (bof3::video::width - 1);
        m_gpu.disp_y = static_cast<int>(y) & (bof3::video::height - 1);
    }

    void DisplayHorizontalRange(unsigned start, unsigned end) override { m_gpu.SetHorizontalRange(start, end); }

    void DisplayVerticalRange(unsigned start, unsigned end) override {
        m_vertical = end > start ? static_cast<int>(end - start) : psx::GpuRegisters::kDefaultHeight;
    }

    void SetDisplayMode(const psx::VideoDisplayMode& mode) override { m_gpu.SetDisplayMode(mode); }
    void SetTexpageMode(const psx::VideoTexpageMode& mode) override;
    void SetTextureWindow(unsigned mx, unsigned my, unsigned ox, unsigned oy) override;
    void SetAreaStart(int x, int y) override;
    void SetAreaEnd(int x, int y) override;
    void SetOffset(int x, int y) override;
    void SetMask(int set, int check) override;

    void ClearImage(const psx::VideoRect& rect, std::uint8_t r, std::uint8_t g, std::uint8_t b) override;
    void LoadImage(const psx::VideoRect& rect, const std::uint32_t* pixels) override;
    void StoreImage(const psx::VideoRect& rect, std::uint32_t* pixels) override;
    void MoveImage(const psx::VideoRect& rect, unsigned x, unsigned y) override;
    int PushPrim(const std::uint32_t* packets, int count) override;

    void FlushBuffer() override {}
    int ExequeSync() override { return 0; }

    [[nodiscard]] psx::FrameInfo GetFrameInfo() const override { return m_gpu.Frame(); }

    bool CaptureSnapshot(std::vector<std::uint8_t>& vram_out, std::vector<std::uint8_t>& gpu_out) override;
    [[nodiscard]] bool ValidateSnapshot(std::span<const std::uint8_t> vram_in,
                                        std::span<const std::uint8_t> gpu_in) const noexcept override;
    bool RestoreSnapshot(std::span<const std::uint8_t> vram_in, std::span<const std::uint8_t> gpu_in) override;

private:
    [[nodiscard]] video::DisplayFormat display_format() const noexcept {
        return m_gpu.display_rgb24 ? video::DisplayFormat::Rgb24 : video::DisplayFormat::Rgb555;
    }
    void apply_registers() noexcept;

    psx::GpuRegisters m_gpu{};
    int m_vertical = psx::GpuRegisters::kDefaultHeight;
};

} // namespace bof3::transition
