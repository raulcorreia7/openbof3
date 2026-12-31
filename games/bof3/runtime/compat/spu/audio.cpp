#include "compat/spu/audio.h"

#include "compat/bus/console.h"
#include "compat/cdrom/cd_xa.h"
#include "compat/compat_platform.hpp"
#include "compat/kernel/backend.h"
#include "compat/kernel/vsync.h"
#include "compat/spu/spu.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <libspu.h>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
long GetVideoMode(void);
void PsxBackend_SpuSetVoiceAttr(SpuVoiceAttr* arg);
void PsxBackend_SpuGetVoiceAttr(SpuVoiceAttr* arg);
void PsxBackend_SpuSetCommonAttr(SpuCommonAttr* attr);
long PsxBackend_SpuSetReverbModeParam(SpuReverbAttr* attr);
void PsxBackend_SpuGetReverbModeParam(SpuReverbAttr* attr);
long PsxBackend_SpuSetReverbDepth(SpuReverbAttr* attr);
}
// NOLINTEND(readability-identifier-naming)

namespace psx {
void PullStudioSamples(SPU& spu, std::span<i16> out, SPUCdPullFn cd_pull, f32 music_volume, f32& depth, i32& hold,
                       bool& armed);
} // namespace psx

namespace {

constexpr usize kChannels = 2u;
constexpr u64 kSampleRate = psx::kSPUSampleRate;
constexpr usize kMaxVBlankFrames = 2048u;
constexpr usize kStereoRingCapacity = 16384u; // Power of two (~371 ms at 44.1 kHz)
constexpr usize kStereoRingMask = kStereoRingCapacity - 1u;

struct MusicDuck {
    f32 depth = 0.0f;
    i32 hold = 0;
    bool armed = true;
};

struct StereoPcmRing {
    std::array<i16, kStereoRingCapacity * kChannels> samples{};
    std::array<i16, kMaxVBlankFrames * kChannels> scratch{};
    usize head = 0u;
    usize count = 0u;

    void Clear() noexcept {
        head = 0u;
        count = 0u;
    }

    void Push(const i16* src, usize frames) noexcept {
        if (src == nullptr || frames == 0u) return;
        if (frames >= kStereoRingCapacity) {
            src += (frames - kStereoRingCapacity) * kChannels;
            frames = kStereoRingCapacity;
            head = 0u;
            count = 0u;
        }
        const usize free_frames = kStereoRingCapacity - count;
        if (frames > free_frames) {
            const usize drop = frames - free_frames;
            head = (head + drop) & kStereoRingMask;
            count -= drop;
        }
        const usize tail = (head + count) & kStereoRingMask;
        const usize first = std::min(frames, kStereoRingCapacity - tail);
        psx::compat::MemoryCopy(samples.data() + (tail * kChannels), src, first * kChannels * sizeof(i16));
        const usize second = frames - first;
        if (second > 0u) {
            psx::compat::MemoryCopy(samples.data(), src + (first * kChannels), second * kChannels * sizeof(i16));
        }
        count += frames;
    }

    [[nodiscard]] usize Drain(i16* dst, usize max_frames) noexcept {
        if (dst == nullptr || max_frames == 0u || count == 0u) return 0u;
        const usize take = std::min(max_frames, count);
        const usize first = std::min(take, kStereoRingCapacity - head);
        psx::compat::MemoryCopy(dst, samples.data() + (head * kChannels), first * kChannels * sizeof(i16));
        const usize second = take - first;
        if (second > 0u) {
            psx::compat::MemoryCopy(dst + (first * kChannels), samples.data(), second * kChannels * sizeof(i16));
        }
        head = (head + take) & kStereoRingMask;
        count -= take;
        return take;
    }
};

struct AudioState {
    psx::SndSnapshotSizeFn snd_snap_size = nullptr;
    psx::SndCaptureSnapshotFn snd_snap_capture = nullptr;
    psx::SndValidateSnapshotFn snd_snap_validate = nullptr;
    psx::SndRestoreSnapshotFn snd_snap_restore = nullptr;
    u64 rate_remainder = 0u;
    f32 music_volume = 1.0f;
    MusicDuck duck;
    StereoPcmRing ring;
};

AudioState s_audio;

void RenderVBlank(i16* out, i32 frames) {
    auto& spu = psx::GlobalSPU();
    if (spu.GetMixQuality() != psx::MixQuality::StudioFloat32) {
        spu.PullSamples(out, frames, psx::XaPullSamples);
        return;
    }
    auto& duck = s_audio.duck;
    psx::PullStudioSamples(spu, {out, static_cast<usize>(frames) * kChannels}, psx::XaPullSamples, s_audio.music_volume,
                           duck.depth, duck.hold, duck.armed);
}

void DrainActiveWorker() noexcept;

class AsyncSPUWorker {
public:
#ifdef __EMSCRIPTEN__
    AsyncSPUWorker() = default;
    ~AsyncSPUWorker() = default;

    AsyncSPUWorker(const AsyncSPUWorker&) = delete;
    AsyncSPUWorker& operator=(const AsyncSPUWorker&) = delete;

    void Dispatch(std::vector<i16>* out, i32 frames, psx::SPUAudioReadyFn on_ready, void* user, f64 factor) {
        if (out == nullptr || frames <= 0) return;
        out->resize(static_cast<usize>(frames) * kChannels);
        RenderVBlank(out->data(), frames);
        if (on_ready != nullptr) on_ready(*out, factor, user);
    }

    void Drain() noexcept {}
#else
    AsyncSPUWorker() = default;
    ~AsyncSPUWorker() { Shutdown(); }

    AsyncSPUWorker(const AsyncSPUWorker&) = delete;
    AsyncSPUWorker& operator=(const AsyncSPUWorker&) = delete;

    void Dispatch(std::vector<i16>* out, i32 frames, psx::SPUAudioReadyFn on_ready, void* user, f64 factor) {
        Drain();
        EnsureStarted();
        out->resize(static_cast<usize>(frames) * kChannels);
        {
            const std::scoped_lock lock(m_mutex);
            m_out = out;
            m_frames = frames;
            m_on_ready = on_ready;
            m_user = user;
            m_factor = factor;
            m_has_job = true;
            m_busy.store(true, std::memory_order_release);
        }
        m_cv.notify_one();
    }

    void Drain() noexcept {
        if (!m_busy.load(std::memory_order_acquire)) return;
        std::unique_lock lock(m_mutex);
        m_done_cv.wait(lock, [this] { return !m_has_job; });
    }

private:
    void EnsureStarted() {
        if (m_thread.joinable()) return;
        m_stop = false;
        m_thread = std::thread([this] { Run(); });
        psx::SetSPUWorkerDrainFn(&DrainActiveWorker);
    }

    void Shutdown() {
        if (!m_thread.joinable()) return;
        {
            const std::scoped_lock lock(m_mutex);
            m_stop = true;
        }
        m_cv.notify_one();
        m_thread.join();
    }

    void Run() {
        for (;;) {
            std::vector<i16>* out = nullptr;
            i32 frames = 0;
            psx::SPUAudioReadyFn on_ready = nullptr;
            void* user = nullptr;
            f64 factor = 1.0;
            {
                std::unique_lock lock(m_mutex);
                m_cv.wait(lock, [this] { return m_has_job || m_stop; });
                if (m_stop && !m_has_job) return;
                out = m_out;
                frames = m_frames;
                on_ready = m_on_ready;
                user = m_user;
                factor = m_factor;
            }
            if (out != nullptr && frames > 0) {
                RenderVBlank(out->data(), frames);
                if (on_ready != nullptr) on_ready(*out, factor, user);
            }
            {
                const std::scoped_lock lock(m_mutex);
                m_has_job = false;
                m_busy.store(false, std::memory_order_release);
            }
            m_done_cv.notify_all();
        }
    }

    std::mutex m_mutex;
    std::condition_variable m_cv;
    std::condition_variable m_done_cv;
    std::atomic<bool> m_busy{false};
    std::vector<i16>* m_out = nullptr;
    i32 m_frames = 0;
    psx::SPUAudioReadyFn m_on_ready = nullptr;
    void* m_user = nullptr;
    f64 m_factor = 1.0;
    bool m_has_job = false;
    bool m_stop = false;
    std::thread m_thread;
#endif
};

AsyncSPUWorker& SPUWorker() {
    static AsyncSPUWorker s_worker;
    return s_worker;
}

void DrainActiveWorker() noexcept {
    SPUWorker().Drain();
}

i32 FramesForOneVBlank() {
    const bool pal = GetVideoMode() != 0;
    const u64 rate_num = pal ? psx::kPalRateNum : psx::kNtscRateNum;
    const auto ntsc_cycles = psx::VSyncCount() == 0u ? psx::kNtscFirstVBlank : psx::kNtscRateDen;
    const u64 rate_den = pal ? psx::kPalRateDen : ntsc_cycles;
    const u64 total = (kSampleRate * rate_den) + s_audio.rate_remainder;
    const u64 frames = total / rate_num;
    s_audio.rate_remainder = total % rate_num;
    return static_cast<i32>(frames);
}

} // namespace

namespace psx {

static_assert(static_cast<i32>(FastForwardAudioMode::TimeStretch) == 0);
static_assert(static_cast<i32>(FastForwardAudioMode::PitchShift) == 1);
static_assert(static_cast<i32>(FastForwardAudioMode::Mute) == 2);

void InitSPU() {
    DrainSPUWorker();
    ActiveConsole()->events.SetVideoModeSource([]() -> i32 { return static_cast<i32>(GetVideoMode()); });
    GlobalSPU().Init();
    s_audio.duck = {};
    s_audio.ring.Clear();
}

void ResetAudioClock() noexcept {
    DrainSPUWorker();
    s_audio.rate_remainder = 0u;
    s_audio.duck = {};
    s_audio.ring.Clear();
}

void PumpAudioVBlank(std::vector<i16>& out) {
    DrainSPUWorker();
    const i32 frames = FramesForOneVBlank();
    out.resize(static_cast<usize>(frames) * kChannels);
    RenderVBlank(out.data(), frames);
}

void PumpAudioVBlankAsync(std::vector<i16>& out, SPUAudioReadyFn on_ready, void* user, f64 factor) {
    const i32 frames = FramesForOneVBlank();
    SPUWorker().Dispatch(&out, frames, on_ready, user, factor);
}

void PumpAudioVBlankToRing() noexcept {
    DrainSPUWorker();
    const i32 frames = FramesForOneVBlank();
    if (frames <= 0) return;
    const usize clamped = std::min(static_cast<usize>(frames), kMaxVBlankFrames);
    RenderVBlank(s_audio.ring.scratch.data(), static_cast<i32>(clamped));
    s_audio.ring.Push(s_audio.ring.scratch.data(), clamped);
}

usize DrainStereoPcm(i16* dst, usize max_frames) noexcept {
    DrainSPUWorker();
    return s_audio.ring.Drain(dst, max_frames);
}

usize PumpAndDrainStereoPcm(i16* dst, usize max_frames) noexcept {
    PumpAudioVBlankToRing();
    return s_audio.ring.Drain(dst, max_frames);
}

usize BufferedStereoFrames() noexcept {
    return s_audio.ring.count;
}

void ClearStereoPcmRing() noexcept {
    DrainSPUWorker();
    s_audio.ring.Clear();
}

void SetAudioMusicVolume(f32 volume) {
    DrainSPUWorker();
    s_audio.music_volume = std::clamp(volume, 0.0f, 1.0f);
    GlobalSPU().SetMusicVolume(volume);
}

void SetAudioSfxVolume(f32 volume) {
    DrainSPUWorker();
    GlobalSPU().SetSfxVolume(volume);
}

void SetAudioVoiceInterpolation(VoiceInterpolation mode) noexcept {
    DrainSPUWorker();
    GlobalSPU().SetVoiceInterpolation(mode);
}

void SetAudioMixQuality(MixQuality quality) noexcept {
    DrainSPUWorker();
    auto& spu = GlobalSPU();
    if (quality != spu.GetMixQuality()) {
        s_audio.duck = {};
        spu.SetReverbQuality(quality == MixQuality::StudioFloat32 ? ReverbQuality::StudioHd : ReverbQuality::Hardware);
        spu.SetMixQuality(quality);
    }
}

void SetAudioStereoWidth(f32 width) noexcept {
    DrainSPUWorker();
    GlobalSPU().SetStereoWidth(width);
}

u32 ActiveSPUVoices() noexcept {
    DrainSPUWorker();
    return GlobalSPU().ActiveVoiceCount();
}

bool CaptureSPUSnapshot(std::vector<u8>& spu_out) {
    DrainSPUWorker();
    spu_out.assign(SPU::SnapshotSize(), 0u);
    if (!GlobalSPU().CaptureSnapshot(spu_out.data(), spu_out.size())) {
        spu_out.clear();
        return false;
    }
    return true;
}

bool RestoreSPUSnapshot(std::span<const u8> spu_in) {
    DrainSPUWorker();
    if (!GlobalSPU().RestoreSnapshot(spu_in.data(), spu_in.size())) return false;
    s_audio.duck = {};
    s_audio.ring.Clear();
    return true;
}

void SetSndSnapshotHooks(SndSnapshotSizeFn size_fn, SndCaptureSnapshotFn capture_fn, SndValidateSnapshotFn validate_fn,
                         SndRestoreSnapshotFn restore_fn) noexcept {
    s_audio.snd_snap_size = size_fn;
    s_audio.snd_snap_capture = capture_fn;
    s_audio.snd_snap_validate = validate_fn;
    s_audio.snd_snap_restore = restore_fn;
}

bool CaptureSndSnapshot(std::vector<u8>& out) {
    DrainSPUWorker();
    const usize libsnd_bytes = s_audio.snd_snap_size != nullptr ? s_audio.snd_snap_size() : 0u;
    out.resize(sizeof(s_audio.rate_remainder) + libsnd_bytes);
    compat::MemoryCopy(out.data(), &s_audio.rate_remainder, sizeof(s_audio.rate_remainder));
    if (libsnd_bytes > 0u && s_audio.snd_snap_capture != nullptr) {
        if (s_audio.snd_snap_capture(out.data() + sizeof(s_audio.rate_remainder), libsnd_bytes) == 0) {
            out.clear();
            return false;
        }
    }
    return true;
}

bool ValidateSndSnapshot(std::span<const u8> in) noexcept {
    const usize libsnd_bytes = s_audio.snd_snap_size != nullptr ? s_audio.snd_snap_size() : 0u;
    if (in.size() != sizeof(u64) + libsnd_bytes) return false;
    if (libsnd_bytes > 0u && s_audio.snd_snap_validate != nullptr) {
        return s_audio.snd_snap_validate(in.data() + sizeof(u64), libsnd_bytes) != 0;
    }
    return true;
}

bool RestoreSndSnapshot(std::span<const u8> in) {
    DrainSPUWorker();
    if (!ValidateSndSnapshot(in)) return false;
    u64 rem = 0u;
    compat::MemoryCopy(&rem, in.data(), sizeof(rem));
    s_audio.rate_remainder = rem;
    const usize libsnd_bytes = in.size() - sizeof(rem);
    if (libsnd_bytes > 0u && s_audio.snd_snap_restore != nullptr) {
        return s_audio.snd_snap_restore(in.data() + sizeof(rem), libsnd_bytes) != 0;
    }
    return true;
}

void SetSPUWriteObserver(SPUWriteObserverFn observer, void* user) {
    SetGlobalSPUWriteObserver(observer, user);
}

} // namespace psx

namespace {

struct PsyqSPUVoiceAttr {
    u32 voice;
    u32 mask;
    SpuVolume volume;
    SpuVolume volmode;
    SpuVolume volumex;
    u16 pitch;
    u16 note;
    u16 sample_note;
    i16 envx;
    u32 addr;
    u32 loop_addr;
    i32 a_mode;
    i32 s_mode;
    i32 r_mode;
    u16 ar;
    u16 dr;
    u16 sr;
    u16 rr;
    u16 sl;
    u16 adsr1;
    u16 adsr2;
};

struct PsyqSPUCommonAttr {
    u32 mask;
    SpuVolume mvol;
    SpuVolume mvolmode;
    SpuVolume mvolx;
    SpuExtAttr cd;
    SpuExtAttr ext;
};

struct PsyqSPUReverbAttr {
    u32 mask;
    i32 mode;
    SpuVolume depth;
    i32 delay;
    i32 feedback;
};

constexpr usize kPsyqSPUVoiceAttrSize = 64u;
constexpr usize kPsyqSPUCommonAttrSize = 40u;
constexpr usize kPsyqSPUReverbAttrSize = 20u;

static_assert(sizeof(PsyqSPUVoiceAttr) == kPsyqSPUVoiceAttrSize);
static_assert(sizeof(PsyqSPUCommonAttr) == kPsyqSPUCommonAttrSize);
static_assert(sizeof(PsyqSPUReverbAttr) == kPsyqSPUReverbAttrSize);

template <typename Dst, typename Src> void CopyVoiceAttr(const Src& src, Dst& dst) noexcept {
    dst.voice = static_cast<decltype(dst.voice)>(src.voice);
    dst.mask = static_cast<decltype(dst.mask)>(src.mask);
    dst.volume = src.volume;
    dst.volmode = src.volmode;
    dst.volumex = src.volumex;
    dst.pitch = src.pitch;
    dst.note = src.note;
    dst.sample_note = src.sample_note;
    dst.envx = src.envx;
    dst.addr = static_cast<decltype(dst.addr)>(src.addr);
    dst.loop_addr = static_cast<decltype(dst.loop_addr)>(src.loop_addr);
    dst.a_mode = src.a_mode;
    dst.s_mode = src.s_mode;
    dst.r_mode = src.r_mode;
    dst.ar = src.ar;
    dst.dr = src.dr;
    dst.sr = src.sr;
    dst.rr = src.rr;
    dst.sl = src.sl;
    dst.adsr1 = src.adsr1;
    dst.adsr2 = src.adsr2;
}

template <typename Dst, typename Src> void CopyReverbAttr(const Src& src, Dst& dst) noexcept {
    dst.mask = static_cast<decltype(dst.mask)>(src.mask);
    dst.mode = src.mode;
    dst.depth = src.depth;
    dst.delay = src.delay;
    dst.feedback = src.feedback;
}

} // namespace

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
void SpuSetVoiceAttr(PsyqSPUVoiceAttr* arg) {
    if (arg == nullptr) return;
    SpuVoiceAttr native{};
    CopyVoiceAttr(*arg, native);
    PsxBackend_SpuSetVoiceAttr(&native);
}

void SpuGetVoiceAttr(PsyqSPUVoiceAttr* arg) {
    if (arg == nullptr) return;
    SpuVoiceAttr native{};
    CopyVoiceAttr(*arg, native);
    PsxBackend_SpuGetVoiceAttr(&native);
    CopyVoiceAttr(native, *arg);
}

void SpuSetCommonAttr(PsyqSPUCommonAttr* attr) {
    if (attr == nullptr) return;
    SpuCommonAttr native{
        .mask = attr->mask,
        .mvol = attr->mvol,
        .mvolmode = attr->mvolmode,
        .mvolx = attr->mvolx,
        .cd = attr->cd,
        .ext = attr->ext,
    };
    PsxBackend_SpuSetCommonAttr(&native);
}

i32 SpuSetReverbModeParam(PsyqSPUReverbAttr* attr) {
    if (attr == nullptr) return -1;
    SpuReverbAttr native{};
    CopyReverbAttr(*attr, native);
    return static_cast<i32>(PsxBackend_SpuSetReverbModeParam(&native));
}

void SpuGetReverbModeParam(PsyqSPUReverbAttr* attr) {
    if (attr == nullptr) return;
    SpuReverbAttr native{};
    CopyReverbAttr(*attr, native);
    PsxBackend_SpuGetReverbModeParam(&native);
    CopyReverbAttr(native, *attr);
}

i32 SpuSetReverbDepth(PsyqSPUReverbAttr* attr) {
    if (attr == nullptr) return -1;
    SpuReverbAttr native{};
    CopyReverbAttr(*attr, native);
    return static_cast<i32>(PsxBackend_SpuSetReverbDepth(&native));
}
}
// NOLINTEND(readability-identifier-naming)
