#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace psx {

// Progressive video clock in Hz divided by the GPU cycles per field (PSX-SPX GPU timings).
inline constexpr u64 kNtscRateNum = 53'693'175ULL;
inline constexpr u64 kNtscCyclesPerLine = 3413ULL;
inline constexpr u64 kNtscFirstVBlank = 240ULL * kNtscCyclesPerLine;
inline constexpr u64 kNtscRateDen = 263ULL * kNtscCyclesPerLine;
inline constexpr u64 kPalRateNum = 53'203'425ULL;
inline constexpr u64 kPalRateDen = 314ULL * 3406ULL;

enum class RngBackend : u8 {
    Original = 0,
    Modern = 1,
};

// Maps the just-advanced retail seed to a 15-bit roll (PsyQ RAND_MAX).
// The platform swaps this function when the backend changes at runtime;
// snapshots store the backend ID above, never the pointer.
using RandMixFn = int (*)(u32 seed) noexcept;

class EventKernel {
public:
    static constexpr usize kEventCount = 16U;
    static constexpr usize kCounterCount = 3U;
    static constexpr usize kDmaChCount = 7U;
    static constexpr usize kPendingCap = 32U;
    static constexpr int kIrqCount = 11;
    static constexpr u32 kValidIrqMask = (1U << static_cast<unsigned>(kIrqCount)) - 1U;
    static constexpr u32 kValidDmaMask = (1U << kDmaChCount) - 1U;
    static constexpr usize kPadPortCount = 2U;
    static constexpr usize kXoshiroStateWords = 4U;

    using EventHandlerFn = i32 (*)();
    using CallbackFn = void (*)();
    using VideoModeFn = i32 (*)();

    EventKernel() noexcept;

    void SetVideoModeSource(VideoModeFn video_mode) noexcept { m_video_mode = video_mode; }

    void Reset();
    void ResetVSyncState();

    [[nodiscard]] u64 VSyncCount() const noexcept { return m_vsync_count; }

    [[nodiscard]] int PendingVBlanks() const noexcept { return m_pending_vblanks; }

    [[nodiscard]] int LastYieldMode() const noexcept { return m_last_yield_mode; }

    void SetPendingVBlanks(int pending) noexcept { m_pending_vblanks = pending; }

    void SetLastYieldMode(int mode) noexcept { m_last_yield_mode = mode; }

    void ConsumeOneVBlank() noexcept;
    void NoteGPUCycles(u32 cycles) noexcept;
    [[nodiscard]] int SyntheticHBlank() noexcept;

    void SetPadBuffers(char* buf_a, int len_a, char* buf_b, int len_b) noexcept;

    [[nodiscard]] char* PadBuffer(usize port) const noexcept {
        return port < kPadPortCount ? m_pad_buffers[port] : nullptr;
    }

    [[nodiscard]] int PadBufferLen(usize port) const noexcept { return port < kPadPortCount ? m_pad_lens[port] : 0; }

    void DmaComplete(int channel);
    void* DmaCallback(int channel, CallbackFn callback);
    void Raise(u32 desc, u32 spec);
    void Poll();
    void VBlank();

    void EnterCriticalSection() noexcept { m_in_critical_section = true; }

    void ExitCriticalSection();

    i32 OpenEvent(u32 desc, u32 spec, i32 mode, EventHandlerFn func);
    i32 CloseEvent(i32 event);
    i32 EnableEvent(i32 event);
    i32 DisableEvent(i32 event);
    i32 TestEvent(i32 event);
    i32 WaitEvent(i32 event);
    void DeliverEvent(u32 ev1, u32 ev2);

    i32 SetRCnt(i32 spec, u16 target, i32 mode);
    i32 ResetRCnt(i32 spec);

    iptr VSyncCallback(CallbackFn f);
    void* InterruptCallback(int irq, CallbackFn cb);

    int ResetCallback();
    int StopCallback();
    int RestartCallback();

    [[nodiscard]] u32 RandSeed() const noexcept { return m_rand_seed; }

    void SetRandSeed(u32 seed) noexcept;

    [[nodiscard]] const std::array<u64, kXoshiroStateWords>& XoshiroState() const noexcept { return m_xoshiro_state; }

    [[nodiscard]] RngBackend GetRngBackend() const noexcept { return m_rng_backend; }

    // All backends advance the same state, so switching preserves the draw position.
    void SetRngBackend(RngBackend backend) noexcept;

    int NextRand() noexcept;

    [[nodiscard]] int CheckCallback() const noexcept { return m_in_interrupt ? 1 : 0; }

    [[nodiscard]] bool IsPal() const noexcept;

    static void RegisterAllowedCallback(CallbackFn fn) noexcept;
    static void RegisterAllowedEventHandler(EventHandlerFn fn) noexcept;

    [[nodiscard]] static bool ValidateVSyncSnapshot(std::span<const u8> data,
                                                    std::optional<u64> expected = std::nullopt) noexcept;
    [[nodiscard]] bool CaptureVSyncSnapshot(std::vector<u8>& out) const;
    [[nodiscard]] bool RestoreVSyncSnapshot(std::span<const u8> data);

private:
    struct EventSlot {
        i32 status = 0;
        u32 desc = 0;
        u32 spec = 0;
        i32 mode = 0;
        EventHandlerFn handler = nullptr;
    };

    struct RootCounter {
        u32 last_us = 0;
        u32 next_us = 0;
        u32 period_us = 0;
        u32 period_frac = 0;
        u32 frac_acc = 0;
        u32 clock_hz = 0;
        u32 ticks_per_us_q15 = 0;
        u32 target = 0;
        bool irq = false;
    };

    struct PendingEvent {
        u32 desc = 0;
        u32 spec = 0;
    };

    static int MixOriginal(u32 seed) noexcept;
    static void SeedXoshiro(u32 seed, std::array<u64, kXoshiroStateWords>& state) noexcept;
    int NextXoshiro() noexcept;

    [[nodiscard]] u32 NowUs() const;
    [[nodiscard]] u32 CounterClock(usize index, i32 mode) const;
    EventSlot* EventAt(i32 event);
    i32 SetEventStatus(i32 event, i32 status);
    void DeliverNow(u32 desc, u32 spec);
    void DispatchDmaCallbacks();
    void ServiceLine(int line);
    void ServicePending();
    void ServiceSingleTimer(usize idx, u32 now);
    void ServiceTimers();

    std::array<EventSlot, kEventCount> m_events{};
    std::array<RootCounter, kCounterCount> m_counters{};
    std::array<PendingEvent, kPendingCap> m_pending{};
    usize m_pending_len = 0;
    CallbackFn m_vsync_callback = nullptr;
    std::array<CallbackFn, kIrqCount> m_irq_callbacks{};
    std::array<CallbackFn, kDmaChCount> m_dma_callbacks{};
    bool m_default_vsync_dispatch = true;
    unsigned m_irq_mask = 1U;
    unsigned m_irq_latched = 0;
    unsigned m_irq_saved_mask = 0;
    unsigned m_dma_pending = 0;
    bool m_callbacks_running = true;
    bool m_in_critical_section = false;
    bool m_in_interrupt = false;
    bool m_any_timer_active = false;

    u64 m_vsync_count = 0;
    u64 m_gpu_cycles_in_vblank = 0;
    int m_pending_vblanks = 0;
    int m_hblank_queries = 0;
    int m_last_yield_mode = 0;
    std::array<char*, kPadPortCount> m_pad_buffers{};
    std::array<int, kPadPortCount> m_pad_lens{};
    u32 m_rand_seed = 0U;
    std::array<u64, kXoshiroStateWords> m_xoshiro_state{};
    RngBackend m_rng_backend = RngBackend::Original;

    VideoModeFn m_video_mode = nullptr;
};

void ResetVSyncState();

[[nodiscard]] u64 VSyncCount();

[[nodiscard]] int PendingVBlanks();

[[nodiscard]] int LastYieldMode();

void ConsumeOneVBlank();
void NoteGPUCycles(u32 cycles) noexcept;

[[nodiscard]] int SyntheticHBlank();

void RefreshPadBuffers();

void RunKernelVBlank();

inline constexpr usize kPadBufferSize = 34;

[[nodiscard]] bool IsPalVideoMode();
void SetPadBuffer(int port, std::span<const char> buffer);

[[nodiscard]] bool ValidateVSyncSnapshot(std::span<const u8> data, std::optional<u64> expected = std::nullopt) noexcept;

[[nodiscard]] bool CaptureVSyncSnapshot(std::vector<u8>& out);

[[nodiscard]] bool RestoreVSyncSnapshot(std::span<const u8> data);

} // namespace psx
