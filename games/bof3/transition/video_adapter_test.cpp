#include "video_adapter.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <vector>

// The standalone surface owns primitive tests. Exercise register and snapshot translation here.
bool verify_video_adapter() {
    bof3::transition::VideoAdapter video;
    video.DisplayEnable(true);
    video.DisplayArea(8, 7);
    video.SetOffset(8, 7);
    video.SetMask(1, 0);
    constexpr std::array<std::uint32_t, 2> dot{0x680000ffu, 0};
    if (video.PushPrim(dot.data(), dot.size()) != 2) return false;
    std::uint32_t words{};
    video.StoreImage({8, 7, 2, 1}, &words);
    if ((words & 0xffffu) != 0x801fu) {
        std::cerr << "The draw offset or mask failed to reach the surface\n";
        return false;
    }
    std::vector<std::uint8_t> vram, registers;
    if (!video.CaptureSnapshot(vram, registers) || !video.ValidateSnapshot(vram, registers) ||
        vram.size() != psx::kCanonicalVramBytes)
        return false;
    video.HardReset();
    if (video.RestoreSnapshot(vram, {}) || video.ValidateSnapshot({}, registers) ||
        !video.RestoreSnapshot(vram, registers))
        return false;
    const auto frame = video.GetFrameInfo();
    if (!frame.display_on || frame.display_x != 8 || frame.display_y != 7) return false;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(frame.display_w) *
                                   static_cast<std::size_t>(frame.display_h) * 4);
    if (!video.rgba(rgba) || rgba[0] != 255 || rgba[1] != 0 || rgba[2] != 0 || rgba[3] != 255) {
        std::cerr << "Presentation lost the restored display region\n";
        return false;
    }
    video.ClearImage({8, 7, 2, 1}, 0, 0, 0);
    video.PushPrim(dot.data(), dot.size());
    video.StoreImage({8, 7, 2, 1}, &words);
    return (words & 0xffffu) == 0x801fu;
}
