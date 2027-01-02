#include "compat/cdrom/movie.h"

#include "compat/bus/console.h"
#include "compat/cdrom/bcd.h"
#include "compat/cdrom/cd.h"
#include "compat/cdrom/cd_xa.h"
#include "compat/cdrom/disc.h"
#include "compat/compat_platform.hpp"
#include "compat/psyq/_abi.h"
#include "compat/psyq/libcd.h"
#include "compat/psyq/libetc.h"
#include "compat/psyq/libgpu.h"
#include "compat/psyq/libpress.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <span>

namespace {

constexpr usize kIndexOffset = 4u;
constexpr usize kCountOffset = 6u;
constexpr usize kNumberOffset = 8u;
constexpr u8 kSubmodeVideo = 0x02u;
constexpr u16 kStreamMagic = 0x160u;
constexpr usize kHeaderBytes = 32u;
constexpr usize kPayloadBytes = psx::kSectorSize - kHeaderBytes;
constexpr usize kMaxFrameBytes = 32768u;
constexpr usize kFramePadBytes = 4u;
constexpr usize kRunLevelWords = 0x8000u / sizeof(u32);
constexpr i32 kScreenWidth = static_cast<i32>(psx::kMovieFrameWidth);
constexpr i32 kScreenHeight = static_cast<i32>(psx::kMovieFrameHeight);
constexpr i32 kSliceWidth = 24; // 24 halfwords = 48 bytes = 16 RGB24 pixels per slice
constexpr i32 kSlicePixelWidth = 16;
constexpr i32 kRgb24Width = kScreenWidth * 3 / 2;
constexpr usize kSliceWords = static_cast<usize>(kSliceWidth * kScreenHeight / 2);
constexpr i32 kMdecRgb24 = 1;
constexpr i32 kClearWidth = 960;
constexpr i32 kClearHeight = 480;
constexpr i32 kVSyncsPerFrame = 2;
constexpr u8 kFullVolume = 128u;
constexpr i32 kExeReadMode = 0x80; // CdlModeSpeed (2x)
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr usize kRgb24BytesPerPixel = 3u;
constexpr usize kMovieRgbaBytes =
    static_cast<usize>(kScreenWidth) * static_cast<usize>(kScreenHeight) * kRgbaBytesPerPixel;

struct LatestMovieState {
    std::array<u8, kMovieRgbaBytes> rgba8{};
    u32 frame_number = 0u;
    bool active = false;
};

struct FrameBuffer {
    u32 number = 0u;
    usize size = 0u;
    std::array<u8, kMaxFrameBytes + kFramePadBytes> bytes{};
};

bool AppendVideoSector(const u8* raw, FrameBuffer& frame) {
    const u8* user = raw + psx::kXaUserOffset;
    const u16 magic = psx::compat::ReadLe16(user);
    const u16 index = psx::compat::ReadLe16(user + kIndexOffset);
    const u16 count = psx::compat::ReadLe16(user + kCountOffset);
    const u32 number = psx::compat::ReadLe32(user + kNumberOffset);
    if (magic != kStreamMagic) return false;
    if (index == 0u) {
        frame.size = 0u;
        frame.number = number;
    }
    const usize space = kMaxFrameBytes - frame.size;
    const usize copy_bytes = std::min(kPayloadBytes, space);
    if (copy_bytes > 0u) {
        psx::compat::MemoryCopy(frame.bytes.data() + frame.size, user + kHeaderBytes, copy_bytes);
        frame.size += copy_bytes;
    }
    return index + 1u == count;
}

class Stream {
public:
    static constexpr usize kQueueFrames = 2u;

    Stream(psx::IDiscSource& disc, psx::DiscFile file, const psx::LogoMovieSpec& spec)
        : m_disc(disc), m_start(file.lba), m_next(file.lba), m_end(file.lba + spec.sectors),
          m_audio_file(spec.audio_file), m_audio_channel(spec.audio_channel) {}

    void Prebuffer() {
        while (m_count < kQueueFrames) {
            const usize slot = (m_current + 1u + m_count) % m_frames.size();
            if (!ReadOneFrame(m_frames[slot])) break;
            ++m_count;
        }
    }

    bool Next() {
        Prebuffer();
        if (m_count == 0u) return false;
        m_current = (m_current + 1u) % m_frames.size();
        --m_count;
        Prebuffer();
        return true;
    }

    [[nodiscard]] u32 CurrentLba() const noexcept { return m_next; }
    [[nodiscard]] u32 SectorsConsumed() const noexcept { return m_next - m_start; }

    FrameBuffer& CurrentFrame() { return m_frames[m_current]; }
    bool ReadInitialFrame() { return ReadOneFrame(CurrentFrame()); }

private:
    bool ReadOneFrame(FrameBuffer& frame) {
        while (m_next < m_end) {
            const u32 lba = m_next++;
            const std::span<const u8> raw = m_disc.SectorView(lba, m_raw_scratch);
            if (raw.empty()) return false;
            const u8 submode = raw[psx::kXaSubmodeOffset];
            if ((submode & psx::kXaSubmodeAudio) != 0u) {
                if (raw[psx::kXaFileOffset] == m_audio_file && raw[psx::kXaChannelOffset] == m_audio_channel) {
                    psx::XaPlay(raw.data(), m_disc.XaPcm(lba, raw));
                }
                continue;
            }
            if ((submode & kSubmodeVideo) != 0u && AppendVideoSector(raw.data(), frame)) {
                return true;
            }
        }
        return false;
    }

    psx::IDiscSource& m_disc;
    u32 m_start;
    u32 m_next;
    u32 m_end;
    u8 m_audio_file;
    u8 m_audio_channel;
    std::array<FrameBuffer, kQueueFrames + 1u> m_frames{};
    std::array<u8, psx::kRawSectorSize> m_raw_scratch{};
    usize m_current = 0u;
    usize m_count = 0u;
};

void WaitCyclesAsVSyncs(u64 cycles, bool is_pal) {
    const u64 per_vblank = psx::CdDrive::CyclesPerVBlank(is_pal);
    const u64 vblanks = (cycles + per_vblank - 1u) / per_vblank;
    for (u64 v = 0u; v < vblanks; ++v) {
        VSync(0);
    }
}

void PaceLogoExeLoad(psx::IDiscSource& disc, StrView exe_path) {
    if (exe_path.empty() || psx::IsFastCdLoadEnabled()) return;
    const auto exe = disc.Find(exe_path);
    if (!exe || exe->size == 0u) return;
    const auto body_sectors = static_cast<i32>((exe->size - 1u) / psx::kSectorSize);
    auto& drive = psx::ActiveConsole()->cd;

    CdlLOC loc{};
    CdIntToPos(static_cast<i32>(exe->lba), &loc);
    CdControl(CdlSetloc, reinterpret_cast<u8*>(&loc), nullptr);
    drive.ReadForTiming(1, kExeReadMode);
    drive.IncludeFileLookup();
    while (CdReadSync(1, nullptr) > 0) {
        VSync(0);
    }
    if (body_sectors > 0) {
        CdIntToPos(static_cast<i32>(exe->lba + 1u), &loc);
        CdControlB(CdlSetloc, reinterpret_cast<u8*>(&loc), nullptr);
        drive.ReadForTiming(body_sectors, kExeReadMode);
        while (CdReadSync(1, nullptr) > 0) {
            VSync(0);
        }
    }
    CdInit();
}

void InitMovieDisplay(std::array<DISPENV, 2>& env, bool is_pal) {
    PadInit(0);
    ResetGraph(0);
    SetDispMask(0);
    SetVideoMode(is_pal ? MODE_PAL : MODE_NTSC);
    SetDefDispEnv(env.data(), 0, 0, kScreenWidth, kScreenHeight);
    SetDefDispEnv(&env[1], 0, kScreenHeight, kScreenWidth, kScreenHeight);
    env[0].isrgb24 = 1;
    env[1].isrgb24 = 1;
    RECT clear{0, 0, kClearWidth, kClearHeight};
    ClearImage(&clear, 0, 0, 0);
    DrawSync(0);
    VSync(0);
    PutDispEnv(&env[1]);
    SetDispMask(1);
}

void CopyRgb24SliceToRgba8(const u8* slice_rgb24, i32 pixel_x, u8* rgba8_out) noexcept {
    if (pixel_x < 0 || pixel_x + kSlicePixelWidth > kScreenWidth) return;
    const usize row_rgb_bytes = static_cast<usize>(kSlicePixelWidth) * kRgb24BytesPerPixel;
    for (i32 row = 0; row < kScreenHeight; ++row) {
        const u8* src = slice_rgb24 + (static_cast<usize>(row) * row_rgb_bytes);
        u8* dst =
            rgba8_out + ((static_cast<usize>(row) * static_cast<usize>(kScreenWidth) + static_cast<usize>(pixel_x)) *
                         kRgbaBytesPerPixel);
        for (i32 col = 0; col < kSlicePixelWidth; ++col) {
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
            dst[kRgb24BytesPerPixel] = std::numeric_limits<u8>::max();
            src += kRgb24BytesPerPixel;
            dst += kRgbaBytesPerPixel;
        }
    }
}

struct MovieDecoder {
    LatestMovieState latest{};
    std::array<DISPENV, 2> env{};
    std::array<std::array<u32, kRunLevelWords>, 2> runlevel{};
    std::array<u32, kSliceWords> slice{};
    usize slot = 0u;
    usize page = 0u;

    void Init(bool is_pal) {
        InitMovieDisplay(env, is_pal);
        DecDCTReset(0);
        DECDCTENV tables{};
        DecDCTPutEnv(DecDCTGetEnv(&tables));
    }

    void DecodeCurrentSlot(i32 y, u32 frame_number) {
        DecDCTReset(1);
        DecDCTin(reinterpret_cast<psyq_ulong_t*>(runlevel[slot].data()), kMdecRgb24);
        i32 pixel_x = 0;
        for (i32 x = 0; x < kRgb24Width; x += kSliceWidth, pixel_x += kSlicePixelWidth) {
            DecDCTout(reinterpret_cast<psyq_ulong_t*>(slice.data()), static_cast<i32>(kSliceWords));
            DecDCToutSync(0);
            CopyRgb24SliceToRgba8(reinterpret_cast<const u8*>(slice.data()), pixel_x, latest.rgba8.data());
            RECT rect{static_cast<i16>(x), static_cast<i16>(y), kSliceWidth, kScreenHeight};
            LoadImage(&rect, slice.data());
        }
        latest.frame_number = frame_number;
        latest.active = true;
        DrawSync(0);
    }

    bool DecodeAndPresent(FrameBuffer& frame, u32 last_frame) {
        psx::compat::MemorySet(frame.bytes.data() + frame.size, 0, kFramePadBytes);
        DecDCTvlc(reinterpret_cast<psyq_ulong_t*>(frame.bytes.data()),
                  reinterpret_cast<psyq_ulong_t*>(runlevel[slot].data()));
        DecodeCurrentSlot(page == 0u ? 0 : kScreenHeight, frame.number);
        VSync(kVSyncsPerFrame);
        PutDispEnv(&env[page]);
        page ^= 1u;
        slot ^= 1u;
        return frame.number < last_frame;
    }
};

void PaceStreamStart(const Stream& stream, u32 file_lba, bool is_pal) {
    if (!psx::IsFastCdLoadEnabled()) {
        const u32 head = psx::ActiveConsole()->cd.HeadLba();
        const u64 seek_cycles = head != file_lba ? psx::CdDrive::SeekCycles(head, file_lba) : 0ULL;
        const u64 prebuffer_cycles = seek_cycles + psx::CdDrive::ReadStartOverheadCycles() +
                                     (static_cast<u64>(stream.SectorsConsumed()) * psx::CdDrive::SectorCycles(true));
        WaitCyclesAsVSyncs(prebuffer_cycles, is_pal);
    }
    psx::ActiveConsole()->cd.SetHeadLba(stream.CurrentLba());
}

} // namespace

namespace psx {

struct MoviePlayback::State {
    std::optional<MovieDecoder> decoder;
    std::optional<Stream> stream;
};

MoviePlayback::MoviePlayback() : m_state(std::make_unique<State>()) {}
MoviePlayback::~MoviePlayback() = default;

void MoviePlayback::Reset() noexcept {
    m_state->stream.reset();
    m_state->decoder.reset();
}

MovieFrameView LatestMovieFrame() noexcept {
    if (!HasActiveConsole()) return {};
    const auto& decoder = ActiveConsole()->movie.m_state->decoder;
    if (!decoder || !decoder->latest.active) return {};
    return MovieFrameView{
        .rgba8 = decoder->latest.rgba8.data(),
        .width = kMovieFrameWidth,
        .height = kMovieFrameHeight,
        .frame_number = decoder->latest.frame_number,
        .active = true,
    };
}

void ClearLatestMovieFrame() noexcept {
    if (!HasActiveConsole()) return;
    auto& decoder = ActiveConsole()->movie.m_state->decoder;
    if (!decoder) return;
    decoder->latest.active = false;
    decoder->latest.frame_number = 0u;
}

bool PlayLogoMovie(IDiscSource& disc, const LogoMovieSpec& spec) {
    const auto file = disc.Find(spec.path);
    if (!file) {
        compat::LogError("disc", "\"{}\" is not on the disc", spec.path);
        return false;
    }

    PaceLogoExeLoad(disc, spec.exe_path);

    auto& movie = ActiveConsole()->movie;
    auto& decoder = movie.m_state->decoder.emplace();
    decoder.Init(spec.is_pal);
    XaReset();
    XaSetVolume({0, 0, 0, 0});

    constexpr u32 kSkipButtons = PADstart | PADRdown;
    auto& stream = movie.m_state->stream.emplace(disc, *file, spec);
    bool have_frame = stream.ReadInitialFrame();
    if (have_frame) PaceStreamStart(stream, file->lba, spec.is_pal);
    XaSetVolume({kFullVolume, 0, kFullVolume, 0});

    while (have_frame && (PadRead(0) & kSkipButtons) == 0u) {
        const bool keep_going = decoder.DecodeAndPresent(stream.CurrentFrame(), spec.last_frame);
        ActiveConsole()->cd.SetHeadLba(stream.CurrentLba());
        have_frame = keep_going && stream.Next();
    }
    ClearLatestMovieFrame();
    XaSetVolume({0, 0, 0, 0});
    XaReset();
    if (!IsFastCdLoadEnabled()) {
        const auto fields = CdDrive::StreamStopCycles() / CdDrive::CyclesPerVBlank(spec.is_pal);
        for (u64 field = 0u; field < fields; ++field) {
            VSync(0);
        }
    }
    SetDispMask(0);
    RECT clear{0, 0, kClearWidth, kClearHeight};
    ClearImage(&clear, 0, 0, 0);
    DrawSync(0);
    decoder.env[0].isrgb24 = 0;
    PutDispEnv(decoder.env.data());
    movie.Reset();
    return true;
}

} // namespace psx
