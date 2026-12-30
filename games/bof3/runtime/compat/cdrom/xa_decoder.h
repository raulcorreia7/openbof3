#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace psx {

inline constexpr int kXaUnityVolume = 128;

struct XaVolume {
    int left_to_left = kXaUnityVolume;
    int left_to_right = 0;
    int right_to_right = kXaUnityVolume;
    int right_to_left = 0;
};

class XaDecoder {
public:
    static constexpr usize kRingCapacity = 32768U;
    static constexpr usize kHalfBandTaps = 14U;
    static constexpr usize kPolyTaps = 12U;

    void Reset();
    void FlushStream();
    void DecodeSector(const u8* raw_sector, std::span<const u8> pcm = {});
    void SetVolume(const XaVolume& volume);
    void SetMute(bool mute);
    usize PullSamples(i16* out, usize num_frames);

    [[nodiscard]] static usize SnapshotSize() noexcept;
    [[nodiscard]] static bool ValidateSnapshot(std::span<const u8> data) noexcept;
    [[nodiscard]] bool CaptureSnapshot(std::vector<u8>& out) const;
    [[nodiscard]] bool RestoreSnapshot(std::span<const u8> data);

    [[nodiscard]] usize BufferedFrames37k() const { return m_ring_count; }

private:
    struct History {
        int newer = 0;
        int older = 0;
    };

    using Frame = std::array<i16, 2>;

    void PushFrame37k(Frame frame);
    [[nodiscard]] Frame PopFrame37k();
    [[nodiscard]] Frame FilterHalfBandOdd() const;
    void PushFrame(Frame frame, bool half_rate);
    void DecodeStereo(const u8* user, bool eight_bit, bool half_rate, const u8* pcm);
    void DecodeMono(const u8* user, bool eight_bit, bool half_rate, const u8* pcm);
    [[nodiscard]] bool AdvancePolyWindow();
    [[nodiscard]] Frame ApplyPolyphase() const;
    [[nodiscard]] Frame MixSample(Frame sample);
    void StepVolumeRamp();

    std::array<Frame, kRingCapacity> m_ring{};
    usize m_ring_read = 0U;
    usize m_ring_count = 0U;
    std::array<History, 2> m_history{};
    std::array<Frame, kHalfBandTaps * 2U> m_half_window{};
    usize m_half_pos = 0U;
    std::array<Frame, kPolyTaps * 2U> m_poly_window{};
    usize m_poly_pos = 0U;
    usize m_poly_phase = 0U;
    bool m_poly_primed = false;

    XaVolume m_target_vol{};
    std::array<float, 4> m_cur_vol = {
        static_cast<float>(kXaUnityVolume),
        0.0F,
        static_cast<float>(kXaUnityVolume),
        0.0F,
    };
    std::array<int, 4> m_cur_vol_i = {
        kXaUnityVolume,
        0,
        kXaUnityVolume,
        0,
    };
    std::array<float, 4> m_vol_step{};
    usize m_vol_ramp_rem = 0U;
    bool m_muted = false;

    Frame m_last_out{};
    Frame m_decay_anchor{};
    usize m_decay_rem = 0U;
    bool m_had_audio = false;
};

} // namespace psx
