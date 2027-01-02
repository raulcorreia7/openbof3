#include "compat/bus/console.h"

#include "compat/bus/address_space.h"
#include "compat/bus/arena.h"
#include "compat/compat_platform.hpp"
#include "compat/kernel/vsync.h"
#include "compat/psyq/kernel.h"
#include "compat/psyq/libetc.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace psx {
namespace {
constexpr u32 kEventSlotMask = 0xFFFFU;

constexpr u32 kSystemClockHz = 33868800U;
constexpr u32 kSystemClockDiv8 = 8U;
constexpr u32 kDotClockHz = 6711647U;
constexpr u32 kHBlankNtscHz = 15734U;
constexpr u32 kHBlankPalHz = 15625U;
constexpr u32 kMinPeriodUs = 32U;
constexpr i32 kMaxCatchupUs = 200000;
constexpr u64 kPalVBlankUs = 20000U;
constexpr u64 kNtscVBlankUsNum = 1001000U;
constexpr u64 kNtscVBlankUsDen = 60U;
constexpr u32 kScaleBase = 15625U;
constexpr u32 kScaleShift = 64U;
constexpr u32 kQ15Mul = 512U;
constexpr u32 kDefaultTarget = 0x10000U;

constexpr int kIrqVBlank = 0;
constexpr int kIrqDma = 3;
constexpr int kIrqRCnt0 = 4;
constexpr int kIrqRCnt2 = 6;

constexpr int kBaseHBlankLine = 0x20;
constexpr int kHBlankStep = 0x10;
constexpr int kMaxIdleHBlankLine = 0xC0;
// PSX-SPX GPU Video Timings: 3413 GPU cycles/HBlank (263 lines) NTSC, 3406 (314 lines) PAL.
constexpr u64 kNtscGPUCyclesPerHBlank = 3413ULL;
constexpr u64 kPalGPUCyclesPerHBlank = 3406ULL;
constexpr int kNtscMaxHBlankLine = 262;
constexpr int kPalMaxHBlankLine = 313;

bool IsDue(u32 deadline_us, u32 now_us) {
    return static_cast<i32>(now_us - deadline_us) >= 0;
}

Console* s_active_console = nullptr;

Console& DefaultConsole() {
    static Console s_default_console;
    return s_default_console;
}

} // namespace

EventKernel::EventKernel() noexcept {
    SeedXoshiro(0U, m_xoshiro_state);
}

int EventKernel::MixOriginal(u32 seed) noexcept {
    constexpr unsigned kRandShift = 16U;
    constexpr u32 kRandMask = 0x7FFFU;
    return static_cast<int>((seed >> kRandShift) & kRandMask);
}

void EventKernel::SeedXoshiro(u32 seed, std::array<u64, kXoshiroStateWords>& state) noexcept {
    state = psx::compat::SeedXoshiro256(seed);
}

int EventKernel::NextXoshiro() noexcept {
    // True stateful xoshiro256++ (2^256 - 1 period, advancing all 4 state words per draw).
    constexpr unsigned kOutputShift = 49U;
    constexpr u64 kRandMask = 0x7FFFULL;
    return static_cast<int>((psx::compat::NextXoshiro256(m_xoshiro_state) >> kOutputShift) & kRandMask);
}

void EventKernel::SetRandSeed(u32 seed) noexcept {
    m_rand_seed = seed;
    SeedXoshiro(seed, m_xoshiro_state);
}

void EventKernel::SetRngBackend(RngBackend backend) noexcept {
    m_rng_backend = backend;
}

int EventKernel::NextRand() noexcept {
    if (m_rng_backend == RngBackend::Modern) {
        return NextXoshiro();
    }
    constexpr u32 kRandMult = 1103515245U;
    constexpr u32 kRandInc = 12345U;
    m_rand_seed = (m_rand_seed * kRandMult) + kRandInc;
    return MixOriginal(m_rand_seed);
}

bool EventKernel::IsPal() const noexcept {
    return m_video_mode != nullptr && m_video_mode() == MODE_PAL;
}

u32 EventKernel::NowUs() const {
    const bool pal = m_video_mode != nullptr && m_video_mode() == MODE_PAL;
    return static_cast<u32>(pal ? m_vsync_count * kPalVBlankUs : m_vsync_count * kNtscVBlankUsNum / kNtscVBlankUsDen);
}

void EventKernel::Reset() {
    const VideoModeFn saved_video = m_video_mode;
    const RngBackend saved_rng = m_rng_backend;
    *this = EventKernel{};
    m_video_mode = saved_video;
    SetRngBackend(saved_rng);
}

void EventKernel::ResetVSyncState() {
    m_vsync_count = 0;
    m_gpu_cycles_in_vblank = 0;
    m_pending_vblanks = 0;
    m_hblank_queries = 0;
    m_last_yield_mode = 0;
}

void EventKernel::ConsumeOneVBlank() noexcept {
    ++m_vsync_count;
    m_gpu_cycles_in_vblank = 0;
    m_hblank_queries = 0;
    if (m_pending_vblanks > 0) {
        --m_pending_vblanks;
    }
}

void EventKernel::NoteGPUCycles(u32 cycles) noexcept {
    m_gpu_cycles_in_vblank += cycles;
}

int EventKernel::SyntheticHBlank() noexcept {
    const bool pal = m_video_mode != nullptr && m_video_mode() == MODE_PAL;
    const u64 per_line = pal ? kPalGPUCyclesPerHBlank : kNtscGPUCyclesPerHBlank;
    const int max_line = pal ? kPalMaxHBlankLine : kNtscMaxHBlankLine;
    const int poll_line = std::min(kBaseHBlankLine + (m_hblank_queries * kHBlankStep), kMaxIdleHBlankLine);
    ++m_hblank_queries;
    const u64 gpu_lines = std::min<u64>(m_gpu_cycles_in_vblank / per_line, static_cast<u64>(max_line));
    return std::min(poll_line + static_cast<int>(gpu_lines), max_line);
}

void EventKernel::SetPadBuffers(char* buf_a, int len_a, char* buf_b, int len_b) noexcept {
    m_pad_buffers = {buf_a, buf_b};
    m_pad_lens = {len_a, len_b};
}

EventKernel::EventSlot* EventKernel::EventAt(i32 event) {
    const auto slot = static_cast<usize>(static_cast<u32>(event) & kEventSlotMask);
    return slot < kEventCount ? &m_events[slot] : nullptr;
}

i32 EventKernel::SetEventStatus(i32 event, i32 status) {
    EventSlot* ev = EventAt(event);
    if (ev == nullptr) {
        return 0;
    }
    if (ev->status != EvStUNUSED) {
        ev->status = status;
    }
    return 1;
}

void EventKernel::DeliverNow(u32 desc, u32 spec) {
    for (EventSlot& ev : m_events) {
        if (ev.status != EvStACTIVE || ev.desc != desc || ev.spec != spec) {
            continue;
        }
        if (ev.mode == EvMdNOINTR) {
            ev.status = EvStALREADY;
        } else if (ev.mode == EvMdINTR && ev.handler != nullptr) {
            ev.handler();
        }
    }
}

void EventKernel::DispatchDmaCallbacks() {
    const unsigned completed = m_dma_pending;
    m_dma_pending = 0;
    for (usize i = 0; i < kDmaChCount; ++i) {
        const CallbackFn cb = m_dma_callbacks[i];
        if (((completed & (1U << i)) != 0U) && cb != nullptr) {
            cb();
        }
    }
}

void EventKernel::ServiceLine(int line) {
    if (line < 0 || line >= kIrqCount) {
        return;
    }
    m_irq_latched &= ~(1U << static_cast<unsigned>(line));
    if (line == kIrqVBlank) {
        DeliverNow(RCntCNT3, EvSpINT);
        DeliverNow(HwVBLANK, EvSpTRAP);
    } else if (line >= kIrqRCnt0 && line <= kIrqRCnt2) {
        DeliverNow(RCntCNT0 + static_cast<u32>(line - kIrqRCnt0), EvSpINT);
    } else if (line == kIrqDma) {
        DispatchDmaCallbacks();
    }
    const auto idx = static_cast<usize>(line);
    const CallbackFn cb = (line == kIrqVBlank && m_default_vsync_dispatch) ? m_vsync_callback : m_irq_callbacks[idx];
    if (cb != nullptr) {
        cb();
    }
}

void EventKernel::ServicePending() {
    if (m_in_interrupt || m_in_critical_section) {
        return;
    }
    m_in_interrupt = true;
    for (;;) {
        if (const unsigned ready = m_irq_latched & m_irq_mask & kValidIrqMask; ready != 0U) {
            ServiceLine(std::countr_zero(ready));
        } else if (m_pending_len > 0U) {
            const PendingEvent ev = m_pending[0];
            --m_pending_len;
            std::move(m_pending.begin() + 1, m_pending.begin() + static_cast<isize>(m_pending_len + 1U),
                      m_pending.begin());
            DeliverNow(ev.desc, ev.spec);
        } else {
            break;
        }
    }
    m_in_interrupt = false;
}

u32 EventKernel::CounterClock(usize index, i32 mode) const {
    if ((mode & RCntMdSC) != 0) {
        return kSystemClockHz;
    }
    if (index == 0U) {
        return kDotClockHz;
    }
    if (index == 1U) {
        const bool pal = (m_video_mode != nullptr && m_video_mode() == MODE_PAL);
        return pal ? kHBlankPalHz : kHBlankNtscHz;
    }
    return kSystemClockHz / kSystemClockDiv8;
}

void EventKernel::ServiceSingleTimer(usize idx, u32 now) {
    RootCounter& c = m_counters[idx];
    if (c.period_us == 0U || !c.irq) {
        return;
    }
    const int line = kIrqRCnt0 + static_cast<int>(idx);
    const unsigned bit = 1U << static_cast<unsigned>(line);
    if (static_cast<i32>(now - c.next_us) > kMaxCatchupUs) {
        c.last_us = now;
        c.next_us = now + c.period_us;
        c.frac_acc = 0;
    }
    while (IsDue(c.next_us, now)) {
        c.last_us = c.next_us;
        c.next_us += c.period_us;
        c.frac_acc += c.period_frac;
        if (c.frac_acc >= c.clock_hz) {
            c.frac_acc -= c.clock_hz;
            ++c.next_us;
        }
        if ((m_irq_mask & bit) != 0U) {
            ServiceLine(line);
        } else {
            m_irq_latched |= bit;
        }
    }
}

void EventKernel::ServiceTimers() {
    if (!m_any_timer_active || m_in_interrupt || m_in_critical_section) {
        return;
    }
    const u32 now = NowUs();
    m_in_interrupt = true;
    for (usize i = 0; i < kCounterCount; ++i) {
        ServiceSingleTimer(i, now);
    }
    m_in_interrupt = false;
    ServicePending();
}

void EventKernel::DmaComplete(int channel) {
    if (channel < 0 || std::cmp_greater_equal(channel, kDmaChCount)) {
        return;
    }
    if (m_dma_callbacks[static_cast<usize>(channel)] != nullptr) {
        m_dma_pending |= 1U << static_cast<unsigned>(channel);
        m_irq_latched |= 1U << kIrqDma;
        ServicePending();
    }
}

void* EventKernel::DmaCallback(int channel, CallbackFn callback) {
    if (channel < 0 || std::cmp_greater_equal(channel, kDmaChCount)) {
        return nullptr;
    }
    const auto idx = static_cast<usize>(channel);
    RegisterAllowedCallback(callback);
    const CallbackFn prev = m_dma_callbacks[idx];
    m_dma_callbacks[idx] = callback;
    if (callback == nullptr) {
        m_dma_pending &= ~(1U << static_cast<unsigned>(channel));
        if (m_dma_pending == 0U) {
            m_irq_latched &= ~(1U << kIrqDma);
        }
    }
    const bool any_dma = std::ranges::any_of(m_dma_callbacks, [](CallbackFn fn) { return fn != nullptr; });
    unsigned& mask = m_callbacks_running ? m_irq_mask : m_irq_saved_mask;
    if (any_dma || m_irq_callbacks[kIrqDma] != nullptr) {
        mask |= 1U << kIrqDma;
    } else {
        mask &= ~(1U << kIrqDma);
    }
    ServicePending();
    return reinterpret_cast<void*>(prev);
}

void EventKernel::Raise(u32 desc, u32 spec) {
    if (m_pending_len < kPendingCap) {
        m_pending[m_pending_len++] = PendingEvent{.desc = desc, .spec = spec};
    }
    ServicePending();
}

void EventKernel::Poll() {
    ServiceTimers();
}

void EventKernel::VBlank() {
    ServiceTimers();
    m_irq_latched |= 1U << kIrqVBlank;
    ServicePending();
}

void EventKernel::ExitCriticalSection() {
    if (!m_in_critical_section) {
        return;
    }
    m_in_critical_section = false;
    ServicePending();
}

i32 EventKernel::OpenEvent(u32 desc, u32 spec, i32 mode, EventHandlerFn func) {
    for (usize i = 0; i < kEventCount; ++i) {
        EventSlot& ev = m_events[i];
        if (ev.status == EvStUNUSED) {
            ev.desc = desc;
            ev.spec = spec;
            ev.mode = mode;
            RegisterAllowedEventHandler(func);
            ev.handler = func;
            ev.status = EvStWAIT;
            return static_cast<i32>(DescEv | static_cast<u32>(i));
        }
    }
    return -1;
}

i32 EventKernel::CloseEvent(i32 event) {
    EventSlot* ev = EventAt(event);
    if (ev == nullptr) {
        return 0;
    }
    ev->status = EvStUNUSED;
    return 1;
}

i32 EventKernel::EnableEvent(i32 event) {
    return SetEventStatus(event, EvStACTIVE);
}

i32 EventKernel::DisableEvent(i32 event) {
    return SetEventStatus(event, EvStWAIT);
}

i32 EventKernel::TestEvent(i32 event) {
    EventSlot* ev = EventAt(event);
    if (ev == nullptr) {
        return 0;
    }
    if (ev->status == EvStALREADY) {
        ev->status = EvStACTIVE;
        return 1;
    }
    ServiceTimers();
    if (ev->status == EvStALREADY) {
        ev->status = EvStACTIVE;
        return 1;
    }
    return 0;
}

i32 EventKernel::WaitEvent(i32 event) {
    EventSlot* ev = EventAt(event);
    if (ev == nullptr) {
        return 0;
    }
    if (ev->status == EvStALREADY) {
        ev->status = EvStACTIVE;
        return 1;
    }
    if (ev->status != EvStACTIVE) {
        return 0;
    }
    const bool was_crit = m_in_critical_section;
    if (was_crit) {
        ExitCriticalSection();
    }
    ServiceTimers();
    const i32 ret = (ev->status == EvStALREADY) ? (ev->status = EvStACTIVE, 1) : 0;
    if (was_crit) {
        EnterCriticalSection();
    }
    return ret;
}

void EventKernel::DeliverEvent(u32 ev1, u32 ev2) {
    DeliverNow(ev1, ev2);
}

i32 EventKernel::SetRCnt(i32 spec, u16 target, i32 mode) {
    const auto idx = static_cast<usize>(static_cast<unsigned>(spec) & kEventSlotMask);
    if (idx >= kCounterCount) {
        return 0;
    }
    RootCounter& c = m_counters[idx];
    const u32 clock = CounterClock(idx, mode);
    const u32 effective_target = target != 0U ? target : kDefaultTarget;
    const u32 scaled = effective_target * kScaleBase;
    const u32 rem = (scaled % clock) * kScaleShift;
    c.clock_hz = clock;
    c.target = effective_target;
    c.period_us = ((scaled / clock) * kScaleShift) + (rem / clock);
    c.period_frac = rem % clock;
    if (c.period_us < kMinPeriodUs) {
        c.period_us = kMinPeriodUs;
        c.period_frac = 0;
    }
    c.ticks_per_us_q15 = ((clock / kScaleBase) * kQ15Mul) + (((clock % kScaleBase) * kQ15Mul) / kScaleBase);
    c.irq = (mode & RCntMdINTR) != 0;
    const u32 now_us = NowUs();
    c.last_us = now_us;
    c.next_us = now_us + c.period_us;
    c.frac_acc = 0;
    m_any_timer_active = true;
    return 1;
}

i32 EventKernel::ResetRCnt(i32 spec) {
    const auto idx = static_cast<usize>(static_cast<unsigned>(spec) & kEventSlotMask);
    if (idx >= kCounterCount) {
        return 0;
    }
    RootCounter& c = m_counters[idx];
    const u32 now_us = NowUs();
    c.last_us = now_us;
    c.next_us = now_us + c.period_us;
    c.frac_acc = 0;
    return 1;
}

iptr EventKernel::VSyncCallback(CallbackFn f) {
    RegisterAllowedCallback(f);
    return reinterpret_cast<iptr>(std::exchange(m_vsync_callback, f));
}

void* EventKernel::InterruptCallback(int irq, CallbackFn cb) {
    if (irq < 0 || irq >= kIrqCount) {
        return nullptr;
    }
    RegisterAllowedCallback(cb);
    const auto idx = static_cast<usize>(irq);
    const CallbackFn prev = std::exchange(m_irq_callbacks[idx], cb);
    if (irq == kIrqVBlank) {
        m_default_vsync_dispatch = false;
    }
    const unsigned bit = 1U << static_cast<unsigned>(irq);
    m_irq_mask = cb != nullptr ? (m_irq_mask | bit) : (m_irq_mask & ~bit);
    ServicePending();
    return reinterpret_cast<void*>(prev);
}

int EventKernel::ResetCallback() {
    if (m_callbacks_running) {
        return 0;
    }
    m_irq_callbacks.fill(nullptr);
    m_vsync_callback = nullptr;
    m_dma_callbacks.fill(nullptr);
    m_dma_pending = 0;
    m_default_vsync_dispatch = true;
    m_irq_mask = 1U << kIrqVBlank;
    m_irq_latched = 0;
    m_callbacks_running = true;
    return 1;
}

int EventKernel::StopCallback() {
    if (!m_callbacks_running) {
        return 0;
    }
    m_irq_saved_mask = m_irq_mask;
    m_irq_mask = 0;
    m_irq_latched = 0;
    m_dma_pending = 0;
    m_callbacks_running = false;
    return 1;
}

int EventKernel::RestartCallback() {
    if (m_callbacks_running) {
        return 0;
    }
    m_irq_mask = m_irq_saved_mask;
    m_callbacks_running = true;
    ServicePending();
    return 1;
}

struct EventSlotSnapshotPod {
    i32 status = 0;
    u32 desc = 0;
    u32 spec = 0;
    i32 mode = 0;
    u32 handler_guest = 0;
};

struct RootCounterSnapshotPod {
    u32 last_us = 0;
    u32 next_us = 0;
    u32 period_us = 0;
    u32 period_frac = 0;
    u32 frac_acc = 0;
    u32 clock_hz = 0;
    u32 ticks_per_us_q15 = 0;
    u32 target = 0;
    u32 irq = 0;
};

struct PendingEventSnapshotPod {
    u32 desc = 0;
    u32 spec = 0;
};

struct EventKernelSnapshotPod {
    u64 count = 0;
    u64 gpu_cycles_in_vblank = 0;
    i32 pending_vblanks = 0;
    i32 hblank_queries = 0;
    i32 last_yield_mode = 0;
    u32 pending_len = 0;
    u32 irq_mask = 1U;
    u32 irq_latched = 0;
    u32 irq_saved_mask = 0;
    u32 dma_pending = 0;
    u32 flags = 0;
    u32 vsync_callback = 0;
    u32 rand_seed = 0;
    std::array<EventSlotSnapshotPod, EventKernel::kEventCount> events{};
    std::array<RootCounterSnapshotPod, EventKernel::kCounterCount> counters{};
    std::array<PendingEventSnapshotPod, EventKernel::kPendingCap> pending{};
    std::array<u32, EventKernel::kIrqCount> irq_callbacks{};
    std::array<u32, EventKernel::kDmaChCount> dma_callbacks{};
};

struct EventKernelSnapshotV2Pod {
    EventKernelSnapshotPod base{};
    std::array<u64, EventKernel::kXoshiroStateWords> xoshiro_state{};
};

constexpr u32 kEventFlagDefaultVSync = 1U << 0U;
constexpr u32 kEventFlagCallbacksRunning = 1U << 1U;
constexpr u32 kEventFlagInCritical = 1U << 2U;
constexpr u32 kEventFlagInInterrupt = 1U << 3U;
constexpr u32 kEventFlagAnyTimerActive = 1U << 4U;
constexpr u32 kEventFlagPalVideoMode = 1U << 5U;
// Bit 6 is reserved; snapshots with it set are rejected.
constexpr u32 kEventFlagModernRng = 1U << 7U;
constexpr u32 kEventFlagsValidMask = kEventFlagDefaultVSync | kEventFlagCallbacksRunning | kEventFlagInCritical |
                                     kEventFlagInInterrupt | kEventFlagAnyTimerActive | kEventFlagPalVideoMode |
                                     kEventFlagModernRng;

namespace {
CallbackAllowlist<EventKernel::CallbackFn>& EventCallbacks() noexcept {
    static CallbackAllowlist<EventKernel::CallbackFn> s_callbacks;
    return s_callbacks;
}

CallbackAllowlist<EventKernel::EventHandlerFn>& EventHandlers() noexcept {
    static CallbackAllowlist<EventKernel::EventHandlerFn> s_handlers;
    return s_handlers;
}

bool ValidEventKernelMasks(const EventKernelSnapshotPod& pod) noexcept {
    return (pod.flags & ~kEventFlagsValidMask) == 0U && pod.pending_len <= EventKernel::kPendingCap &&
           (pod.irq_mask & ~EventKernel::kValidIrqMask) == 0U &&
           (pod.irq_latched & ~EventKernel::kValidIrqMask) == 0U &&
           (pod.irq_saved_mask & ~EventKernel::kValidIrqMask) == 0U &&
           (pod.dma_pending & ~EventKernel::kValidDmaMask) == 0U;
}

bool ValidEventKernelCallbacks(const EventKernelSnapshotPod& pod) noexcept {
    EventKernel::CallbackFn cb = nullptr;
    if (!EventCallbacks().Resolve(pod.vsync_callback, cb)) {
        return false;
    }
    for (const EventSlotSnapshotPod& slot : pod.events) {
        EventKernel::EventHandlerFn handler = nullptr;
        if (!EventHandlers().Resolve(slot.handler_guest, handler)) {
            return false;
        }
    }
    for (const u32 guest : pod.irq_callbacks) {
        if (!EventCallbacks().Resolve(guest, cb)) {
            return false;
        }
    }
    for (const u32 guest : pod.dma_callbacks) {
        if (!EventCallbacks().Resolve(guest, cb)) {
            return false;
        }
    }
    return true;
}
} // namespace

void EventKernel::RegisterAllowedCallback(CallbackFn fn) noexcept {
    EventCallbacks().Register(fn);
}

void EventKernel::RegisterAllowedEventHandler(EventHandlerFn fn) noexcept {
    EventHandlers().Register(fn);
}

bool EventKernel::ValidateVSyncSnapshot(std::span<const u8> data, std::optional<u64> expected) noexcept {
    if (data.size() != sizeof(EventKernelSnapshotPod) && data.size() != sizeof(EventKernelSnapshotV2Pod)) {
        return false;
    }
    EventKernelSnapshotPod pod{};
    psx::compat::MemoryCopy(&pod, data.data(), sizeof(pod));
    return ValidEventKernelMasks(pod) && (!expected || pod.count == *expected) && ValidEventKernelCallbacks(pod);
}

namespace {
u32 RngBackendFlag(RngBackend backend) noexcept {
    return backend == RngBackend::Modern ? kEventFlagModernRng : 0U;
}

RngBackend RngBackendFromFlags(u32 flags) noexcept {
    return (flags & kEventFlagModernRng) != 0U ? RngBackend::Modern : RngBackend::Original;
}

template <typename FnPtr> u32 PackCallbackPtr(FnPtr fn) noexcept {
    return PackableGuestAddress(reinterpret_cast<const void*>(reinterpret_cast<uptr>(fn)));
}

template <typename FnPtr, usize N>
void PackCallbackArray(const std::array<FnPtr, N>& src, std::array<u32, N>& dst) noexcept {
    for (usize i = 0; i < N; ++i) {
        dst[i] = PackCallbackPtr(src[i]);
    }
}

template <usize N>
void ResolveCallbackArray(const std::array<u32, N>& src, std::array<EventKernel::CallbackFn, N>& dst) noexcept {
    for (usize i = 0; i < N; ++i) {
        EventKernel::CallbackFn cb = nullptr;
        (void)EventCallbacks().Resolve(src[i], cb);
        dst[i] = cb;
    }
}
} // namespace

bool EventKernel::CaptureVSyncSnapshot(std::vector<u8>& out) const {
    EventKernelSnapshotPod pod{
        .count = m_vsync_count,
        .gpu_cycles_in_vblank = m_gpu_cycles_in_vblank,
        .pending_vblanks = static_cast<i32>(m_pending_vblanks),
        .hblank_queries = static_cast<i32>(m_hblank_queries),
        .last_yield_mode = static_cast<i32>(m_last_yield_mode),
        .pending_len = static_cast<u32>(m_pending_len),
        .irq_mask = m_irq_mask,
        .irq_latched = m_irq_latched,
        .irq_saved_mask = m_irq_saved_mask,
        .dma_pending = m_dma_pending,
        .flags = (m_default_vsync_dispatch ? kEventFlagDefaultVSync : 0U) |
                 (m_callbacks_running ? kEventFlagCallbacksRunning : 0U) |
                 (m_in_critical_section ? kEventFlagInCritical : 0U) | (m_in_interrupt ? kEventFlagInInterrupt : 0U) |
                 (m_any_timer_active ? kEventFlagAnyTimerActive : 0U) | (IsPal() ? kEventFlagPalVideoMode : 0U) |
                 RngBackendFlag(m_rng_backend),
        .vsync_callback = PackCallbackPtr(m_vsync_callback),
        .rand_seed = m_rand_seed,
    };
    for (usize i = 0; i < kEventCount; ++i) {
        pod.events[i] = {m_events[i].status, m_events[i].desc, m_events[i].spec, m_events[i].mode,
                         PackCallbackPtr(m_events[i].handler)};
    }
    for (usize i = 0; i < kCounterCount; ++i) {
        const RootCounter& c = m_counters[i];
        pod.counters[i] = {c.last_us,  c.next_us,          c.period_us, c.period_frac,  c.frac_acc,
                           c.clock_hz, c.ticks_per_us_q15, c.target,    c.irq ? 1U : 0U};
    }
    for (usize i = 0; i < kPendingCap; ++i) {
        pod.pending[i] = {m_pending[i].desc, m_pending[i].spec};
    }
    PackCallbackArray(m_irq_callbacks, pod.irq_callbacks);
    PackCallbackArray(m_dma_callbacks, pod.dma_callbacks);
    EventKernelSnapshotV2Pod v2{.base = pod, .xoshiro_state = m_xoshiro_state};
    out.resize(sizeof(v2));
    psx::compat::MemoryCopy(out.data(), &v2, sizeof(v2));
    return true;
}

namespace {
void RestoreKernelTables(const EventKernelSnapshotPod& pod, auto& events, auto& counters, auto& pending) {
    for (usize i = 0; i < EventKernel::kEventCount; ++i) {
        const auto& e = pod.events[i];
        EventKernel::EventHandlerFn handler = nullptr;
        (void)EventHandlers().Resolve(e.handler_guest, handler);
        events[i] = {e.status, e.desc, e.spec, e.mode, handler};
    }
    for (usize i = 0; i < EventKernel::kCounterCount; ++i) {
        const RootCounterSnapshotPod& s = pod.counters[i];
        counters[i] = {s.last_us,  s.next_us,          s.period_us, s.period_frac, s.frac_acc,
                       s.clock_hz, s.ticks_per_us_q15, s.target,    s.irq != 0U};
    }
    for (usize i = 0; i < EventKernel::kPendingCap; ++i) {
        pending[i] = {pod.pending[i].desc, pod.pending[i].spec};
    }
}
} // namespace

bool EventKernel::RestoreVSyncSnapshot(std::span<const u8> data) {
    if (!ValidateVSyncSnapshot(data)) {
        return false;
    }
    EventKernelSnapshotPod pod{};
    psx::compat::MemoryCopy(&pod, data.data(), sizeof(pod));
    m_vsync_count = pod.count;
    m_gpu_cycles_in_vblank = pod.gpu_cycles_in_vblank;
    m_pending_vblanks = static_cast<int>(pod.pending_vblanks);
    m_hblank_queries = static_cast<int>(pod.hblank_queries);
    m_last_yield_mode = static_cast<int>(pod.last_yield_mode);
    m_pending_len = pod.pending_len;
    m_irq_mask = pod.irq_mask;
    m_irq_latched = pod.irq_latched;
    m_irq_saved_mask = pod.irq_saved_mask;
    m_dma_pending = pod.dma_pending;
    m_default_vsync_dispatch = (pod.flags & kEventFlagDefaultVSync) != 0U;
    m_callbacks_running = (pod.flags & kEventFlagCallbacksRunning) != 0U;
    m_in_critical_section = (pod.flags & kEventFlagInCritical) != 0U;
    m_in_interrupt = (pod.flags & kEventFlagInInterrupt) != 0U;
    m_any_timer_active = (pod.flags & kEventFlagAnyTimerActive) != 0U;
    m_rand_seed = pod.rand_seed;
    if (data.size() == sizeof(EventKernelSnapshotV2Pod)) {
        EventKernelSnapshotV2Pod v2{};
        psx::compat::MemoryCopy(&v2, data.data(), sizeof(v2));
        m_xoshiro_state = v2.xoshiro_state;
    } else {
        SeedXoshiro(m_rand_seed, m_xoshiro_state);
    }
    SetRngBackend(RngBackendFromFlags(pod.flags));
    (void)EventCallbacks().Resolve(pod.vsync_callback, m_vsync_callback);
    RestoreKernelTables(pod, m_events, m_counters, m_pending);
    ResolveCallbackArray(pod.irq_callbacks, m_irq_callbacks);
    ResolveCallbackArray(pod.dma_callbacks, m_dma_callbacks);
    return true;
}

Console::Console() {
    cd.SetXaDecoder(&xa);
}

void Console::Init() {
    if (arenas.HasBorrows()) {
        return;
    }
    spu.Init();
    xa.Reset();
    cd.SetXaDecoder(&xa);
    cd.Reset();
    movie.Reset();
    events.Reset();
    memcards.Reset();
    arenas.Reset();
}

void Console::SoftReset() {
    if (arenas.HasBorrows()) {
        return;
    }
    spu.Reset(true);
    xa.Reset();
    cd.Reset();
    movie.Reset();
    events.ResetVSyncState();
    memcards.Reset();
    arenas.Reset();
}

void Console::Shutdown() {
    memcards.FlushDirty();
    xa.Reset();
    cd.Reset();
    movie.Reset();
    events.Reset();
}

bool HasActiveConsole() noexcept {
    return s_active_console != nullptr;
}

Console* ActiveConsole() {
    if (s_active_console == nullptr) {
        s_active_console = &DefaultConsole();
        SetActiveArenas(&s_active_console->arenas);
    }
    return s_active_console;
}

Console* SetActiveConsole(Console* console) noexcept {
    Console* prev = s_active_console;
    s_active_console = console;
    SetActiveArenas(console != nullptr ? &console->arenas : nullptr);
    return prev;
}

std::span<const u8> ActiveArenaRamSpan() noexcept {
    const MemoryArenas* arenas = ActiveArenas();
    if (arenas == nullptr) {
        return {};
    }
    return {arenas->Resolve(kArenaRangeBase), kArenaTotalBytes};
}

bool CanonicalizeActiveScratchpad(std::span<u8> out) noexcept {
    const MemoryArenas* arenas = ActiveArenas();
    if (arenas == nullptr || out.size() < kArenaScratchpadBytes) {
        return false;
    }
    return arenas->CanonicalizeScratchpad(out.first<kArenaScratchpadBytes>());
}

u8* ResolveGuestByte(u32 address) noexcept {
    return HostPointer(address);
}

u32 TryPackGuestAddress(const void* host) noexcept {
    return PackableGuestAddress(host);
}

bool IsValidConsoleGuestAddress(u32 address) noexcept {
    return IsValidGuestAddress(address);
}

bool FitsConsoleSnapshotRegion(u32 address, u64 size) noexcept {
    return FitsSnapshotRegion(address, size);
}

std::span<const u8> ConsoleLowGuestRam() noexcept {
    return LowGuestRam();
}

bool RestoreConsoleLowGuestRam(std::span<const u8> bytes) noexcept {
    return RestoreLowGuestRam(bytes);
}

void ResetConsoleGuestRam() noexcept {
    ResetGuestRam();
}

void SeedConsoleKernelRam() {
    SeedKernelRam();
}

void SetConsoleStaticImageAnchor(const void* anchor) noexcept {
    SetStaticImageAnchor(anchor);
}

bool ConsoleHasGPUTagHostFallback() noexcept {
    return HasGPUTagHostFallback();
}

void ClearConsoleGPUTagHostFallback() noexcept {
    ClearGPUTagHostFallback();
}

} // namespace psx

// NOLINTBEGIN(readability-identifier-naming)
extern "C" void psx_register_event_callback(void (*fn)()) {
    psx::EventKernel::RegisterAllowedCallback(fn);
}

extern "C" int psx_resolve_event_callback(u32 guest, void (**out)()) {
    psx::EventKernel::CallbackFn resolved = nullptr;
    if (!psx::EventCallbacks().Resolve(guest, resolved)) {
        return 0;
    }
    if (out != nullptr) {
        *out = resolved;
    }
    return 1;
}

// NOLINTEND(readability-identifier-naming)
