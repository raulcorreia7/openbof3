#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace psx {

struct ResamplerStats {
    float ring_fill_ms = 0.0F;
    float ring_fill_pct = 0.0F;
    float hardware_period_ms = 0.0F;
    float total_latency_ms = 0.0F;
    float target_fill_ms = 0.0F;
    float drc_ratio = 1.0F;
    u32 underruns = 0U;
    u32 overflows = 0U;
    u32 dropped_frames = 0U;
};

class AudioRingResampler {
public:
    static constexpr u32 kRingFrames = 16384U;
    static constexpr u32 kRingMask = kRingFrames - 1U;
    static constexpr u32 kChannels = 2U;
    static constexpr u32 kFadeFrames = 64U;
    static constexpr u32 kSourceRate = 44100U;
    static constexpr u32 kHighWaterHeadroom = 4096U;
    static constexpr usize kCacheLine = 64U;
    static constexpr usize kResampleTaps = 48U;
    static constexpr u32 kResamplePhaseCount = 256U;
    static constexpr u32 kMaxDecimFactor = 32U;
    static constexpr u32 kStretchWindow = 512U;
    static constexpr u32 kStretchHop = 256U;
    static constexpr i32 kStretchSearch = 256;
    static constexpr usize kStretchRingFrames = 8192U;
    static constexpr double kTimeStretchRatioEpsilon = 1e-4;
    static constexpr u32 kMinPitchShiftFactor = 2U;
    static constexpr u32 kRecoveryFillFrames = 1024U;

    void Configure(u32 dev_freq, u32 dev_frames);
    void SetLatencyTargetMs(int target_ms);
    void ArmSmoothRamp();
    void Flush();
    void RequestRefill();
    void RequestRecovery();
    // The consumer reserves the entire callback before splitting it into smaller pulls.
    void ReserveCallbackFrames(u32 frames);

    u32 Push(const i16* src, u32 frames);
    u32 PushFloat(const float* src, u32 frames);
    u32 PushDecimated(const i16* src, u32 frames, unsigned factor);
    u32 PushPitchShifted(const i16* src, u32 frames, double factor);
    u32 PushTimeStretched(const i16* src, u32 frames, double factor);
    void Pull(i16* dst, u32 out_frames, bool paused, float target_gain);
    void PullFloat(float* dst, u32 out_frames, bool paused, float target_gain);

    [[nodiscard]] u32 FillFrames() const;

    [[nodiscard]] u32 TargetFillFrames() const { return m_target_fill.load(std::memory_order_relaxed); }

    [[nodiscard]] u32 HighWaterFrames() const { return TargetFillFrames() + kHighWaterHeadroom; }

    [[nodiscard]] u32 DeviceFreq() const { return m_dev_freq; }

    [[nodiscard]] u32 DeviceFrames() const { return m_dev_frames; }

    [[nodiscard]] ResamplerStats Stats() const;

private:
    using Frame = std::array<float, kChannels>;
    using IntFrame = std::array<i16, kChannels>;
    enum class InputMode : u8 {
        None = 0,
        Pcm = 1,
        PitchShift = 2,
        TimeStretch = 3,
    };
    static constexpr usize kResampleHalf = kResampleTaps / 2U;
    static constexpr usize kResampleHistory = 64U;
    static constexpr usize kResampleHistoryMask = kResampleHistory - 1U;
    static constexpr usize kDecimHalfPerFactor = 16U;
    static constexpr usize kDecimMaxHalf = kDecimHalfPerFactor * kMaxDecimFactor;
    static constexpr usize kDecimTaps = (2U * kDecimMaxHalf) + 1U;
    static constexpr usize kDecimHistory = 2048U;
    static constexpr usize kDecimHistoryMask = kDecimHistory - 1U;
    static constexpr u32 kPitchMaxHalf = 128U;
    static constexpr usize kPitchMaxTaps = (2U * kPitchMaxHalf) + 1U;
    static constexpr u32 kPitchPhases = 32U;
    static constexpr double kPitchFactorRecalcThreshold = 0.02;
    static constexpr usize kDiscontinuityQueue = 16U;

    void BuildResampleFilter(double cutoff) noexcept;
    void BuildDecimFilter(u32 factor) noexcept;
    void BuildPitchFilter(double factor) noexcept;
    [[nodiscard]] IntFrame ComputePitchSample(u64 center_i, double frac) const noexcept;
    void ResetBufferState(u32 target);
    void ResetEpochAtomics() noexcept;
    void ResetFilterAndRateState(u32 target) noexcept;
    void InitStretchWindow() noexcept;
    void StartCalibration() noexcept;
    void ResetDecimator() noexcept;
    void ResetStretchState() noexcept;
    [[nodiscard]] IntFrame ComputeDecimSample(u64 base, usize half_size, usize coeff_first) const noexcept;
    [[nodiscard]] double ComputeStretchTargetEnergy() const noexcept;
    [[nodiscard]] double ScoreStretchCandidate(i64 start, double target_energy) const noexcept;
    [[nodiscard]] i32 FindStretchOffset(double target_energy) const noexcept;
    void EmitStretchHop(u64 start, i16* out) noexcept;
    void MarkInputMode(InputMode mode, u32 factor, double ratio = 0.0);
    void MarkDiscontinuity(u32 position) noexcept;
    void LoadDiscontinuities() noexcept;
    template <typename Sample>
    u32 WriteRingImpl(const Sample* src, u32 frames, std::vector<Sample>& ring, bool float_mode);
    u32 WriteRing(const i16* src, u32 frames);
    u32 WriteRingFloat(const float* src, u32 frames);
    [[nodiscard]] Frame ReadRingFrame(u32 idx, bool float_mode) const noexcept;
    void PrimeFilter(u32 w, u32& r, bool float_mode) noexcept;
    using ResampleFirDotFn = Frame (*)(const float* samples, const float* c0, const float* c1, float a,
                                       usize taps) noexcept;
    [[nodiscard]] Frame ComputeResampled(u32 pos, double frac, ResampleFirDotFn fir_dot) const noexcept;
    void AdvanceBoundaryQueue(u32 pos, double frac) noexcept;
    [[nodiscard]] double ApplyBoundaryFadeIn(double gain) noexcept;
    [[nodiscard]] float BoundaryGain(u32 pos, double frac, double step) noexcept;
    [[nodiscard]] Frame NextUnderrunFrame(float target_gain);
    [[nodiscard]] Frame NextGainScaled(float left, float right, float target_gain);
    void ResetRateServo() noexcept;
    [[nodiscard]] double UpdateRateCalibration(u32 avail) noexcept;
    [[nodiscard]] double UpdateRateStep(u32 avail, bool active) noexcept;
    void ApplyTargetFillEpoch(u32 w, u32& r, bool paused) noexcept;
    bool HandleBufferOverrun(u32 w, u32& r) noexcept;
    [[nodiscard]] double PrepareCallback(u32 w, u32& r, bool paused) noexcept;
    void ApplyFlushEpoch(u32 w, u32& r);
    void ApplyRecoveryEpoch();
    void ApplyRefillEpoch();
    void ApplyRampEpoch();
    void ApplyPendingRequests(u32 w, u32& r);
    void StartCrossfade() noexcept;
    void EnterUnderrun(bool paused);
    bool EnsureStreamReady(u32 w, u32& r, bool float_mode);
    bool FillFilterToCurrentPos(u32 w, u32& r, bool float_mode);
    [[nodiscard]] Frame ApplyFadeIn(Frame raw) noexcept;
    [[nodiscard]] Frame NextResampledFrame(u32 w, u32& r, bool paused, float target_gain, double step, bool float_mode,
                                           ResampleFirDotFn fir_dot);
    template <typename SampleT> void PullImpl(SampleT* dst, u32 out_frames, bool paused, float target_gain);

    using Position = std::atomic<u32>;
    alignas(kCacheLine) Position m_write_pos{0U};
    [[maybe_unused]] std::array<std::byte, kCacheLine - sizeof(Position)> m_cursor_padding{};
    alignas(kCacheLine) Position m_read_pos{0U};

    u32 m_dev_freq = kSourceRate;
    u32 m_dev_frames = 512U;
    u32 m_min_safe_fill = 1024U;
    double m_callback_seconds = 512.0 / 48000.0;
    double m_ema_alpha = 0.01;
    int m_requested_latency_ms = 35;
    std::atomic<u32> m_target_fill{1024U};
    std::atomic<u32> m_target_epoch{0U};
    double m_base_step = 1.0;
    u32 m_callback_frames_remaining = 0U;
    u32 m_last_reserved_frames = 0U;
    double m_callback_step = 1.0;
    bool m_callback_step_valid = false;
    float m_hardware_period_ms = 0.0F;

    std::atomic<u32> m_ramp_epoch{0U};
    std::atomic<u32> m_refill_epoch{0U};
    std::atomic<u32> m_flush_epoch{0U};
    std::atomic<u32> m_flush_target{0U};
    std::atomic<float> m_last_drc_ratio{1.0F};
    std::atomic<u32> m_underrun_count{0U};
    std::atomic<u32> m_overflow_count{0U};
    std::atomic<u32> m_dropped_frames{0U};
    std::atomic<u32> m_recovery_epoch{0U};
    u32 m_seen_target_epoch = 0U;
    u32 m_seen_ramp_epoch = 0U;
    u32 m_seen_refill_epoch = 0U;
    u32 m_seen_flush_epoch = 0U;
    u32 m_seen_recovery_epoch = 0U;
    bool m_recovery_pending = false;

    std::vector<i16> m_ring = std::vector<i16>(static_cast<usize>(kRingFrames) * kChannels, 0);
    std::vector<float> m_float_ring = std::vector<float>(static_cast<usize>(kRingFrames) * kChannels, 0.0F);
    std::atomic<bool> m_float_mode{false};

    // Consumer-side windowed-sinc interpolator state.
    std::vector<float> m_coeff =
        std::vector<float>((static_cast<usize>(kResamplePhaseCount) + 1U) * kResampleTaps, 0.0F);
    // Mirror the first kResampleTaps frames past the end so ComputeResampled reads contiguously
    // without per-tap ring masking, enabling SIMD auto-vectorization.
    std::array<Frame, kResampleHistory + kResampleTaps> m_hist{};
    bool m_primed = false;
    bool m_has_played = false;
    bool m_in_underrun = true;
    u32 m_pos = 0U;
    double m_frac = 0.0;
    double m_ema_avail = 1024.0;
    double m_center_fill = 0.0;
    double m_cal_ema = 0.0;
    bool m_center_valid = false;
    bool m_cal_ema_valid = false;
    u32 m_calibration_remaining = 0U;
    double m_smoothed_skew = 0.0;
    float m_cur_gain = 0.0F;
    Frame m_last_sample{};
    Frame m_fade_anchor{};
    u32 m_fade_out_rem = 0U;
    u32 m_fade_in_rem = 0U;

    // Discontinuity fade markers queued by the producer at speed changes.
    std::array<std::atomic<u32>, kDiscontinuityQueue> m_disc_pos{};
    std::atomic<u32> m_disc_write{0U};
    std::atomic<u32> m_disc_read{0U};
    std::array<u32, kDiscontinuityQueue> m_pending_disc{};
    usize m_pending_disc_head = 0U;
    usize m_pending_disc_count = 0U;
    bool m_boundary_active = false;
    u32 m_boundary_pos = 0U;
    u32 m_boundary_fade_in_rem = 0U;

    // Producer-side anti-aliased continuous decimator used for fast-forward.
    InputMode m_input_mode = InputMode::None;
    u32 m_input_factor = 0U;
    double m_input_ratio = 0.0;
    u32 m_decim_half = 0U;
    u64 m_decim_received = 0U;
    u64 m_decim_center = 0U;
    std::array<float, kDecimTaps> m_decim_coeff{};
    std::vector<IntFrame> m_decim_hist = std::vector<IntFrame>(kDecimHistory, IntFrame{});
    double m_pitch_center = 0.0;
    double m_pitch_cached_factor = 0.0;
    u32 m_pitch_half = 0U;
    u32 m_pitch_taps = 0U;
    std::vector<float> m_pitch_coeff =
        std::vector<float>((static_cast<usize>(kPitchPhases) + 1U) * kPitchMaxTaps, 0.0F);

    // Producer-side WSOLA time stretcher for pitch-preserving fast-forward.
    std::array<float, kStretchWindow> m_stretch_hann{};
    std::vector<IntFrame> m_stretch_ring = std::vector<IntFrame>(kStretchRingFrames, IntFrame{});
    std::array<Frame, kStretchHop> m_stretch_tail{};
    std::array<IntFrame, kStretchHop> m_stretch_match{};
    u64 m_stretch_received = 0U;
    double m_stretch_center = static_cast<double>(kStretchWindow);
    bool m_stretch_have_match = false;
};

} // namespace psx
