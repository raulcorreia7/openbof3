#include "streams.hpp"

#include <bof3/content/retail/str.hpp>
#include <engine/base/bytes.hpp>

#include "disc_layout.hpp"
#include "mdec.hpp"

#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace bof3::importer {
namespace {

using bof3::retail::XaSector;
using core::AudioClip;
using sim::RenderImage;

constexpr usize kGeneCueTableOffset = 0xed9c4u;
constexpr u16 kCueChannelBoundaryBit = 0x8000u;
constexpr u32 kGeneCueIndex = 9;
constexpr u32 kExpectedCue9End = 90;
constexpr u32 kSectorsPerCueUnit = 8;
constexpr u32 kCueTailTrimSectors = 150;
constexpr u32 kCdDoubleSpeedSectorsPerSec = 150;
constexpr usize kXaCoding8BitFlag = 0x10;
constexpr usize kXaCodingHalfRateFlag = 4;
constexpr u32 kXaHalfSampleRate = 18900;
constexpr u32 kXaFullSampleRate = 37800;
constexpr usize kXaSoundGroupsPerSector = 18;
constexpr usize kXaSoundGroupBytes = 128;
constexpr usize kXaBlocksPerGroup = 8;
constexpr usize kXaHeaderOffset = 4;
constexpr usize kXaPayloadOffset = 16;
constexpr usize kXaWordsPerSampleRow = 4;
constexpr usize kXaNibbleBits = 4;
constexpr i32 kXaNibbleMask = 15;
constexpr u8 kXaFilterShiftMask = 63;
constexpr usize kXaSamplesPerBlock = 28;
constexpr u64 kMovieRgbaBudgetBytes = 256u * 1024u * 1024u;
constexpr usize kRgbaChannels = 4;
constexpr usize kXaChannelCount = 256;
constexpr u8 kXaSubmodeVideoFlag = 2;
constexpr u8 kXaSubmodeAudioFlag = 4;

// GAME + 0x12c98 calls the XA player with scenario cue 9. SLUS + 0xcd744
// advances a second word and changes channel at each high-bit boundary.
// The player ends 150 physical sectors before the following cue boundary.
u32 GeneDuration(const DiscSource& disc, const DiscFileEntry& file) {
    using core::ReadLe;
    const auto exe = disc.ReadFile("slus_004.22");
    if (!exe) throw std::runtime_error(exe.error());
    const ByteSpan data{*exe};
    const auto number = ReadLe<u32>(data, 0xed230);
    if (!number || (file.lba != 0u && DiscSector(data, *number) != file.lba))
        throw std::runtime_error("scenario XA file mismatch");
    usize offset = kGeneCueTableOffset;
    u32 channel = 0;
    for (u32 cue = 0; cue < kGeneCueIndex; ++cue) {
        if (ReadLe<u16>(data, offset).value() & kCueChannelBoundaryBit) {
            ++channel;
            offset += 2;
        }
        offset += 2;
    }
    const u32 first = ReadLe<u16>(data, offset).value() & 0x7fffu;
    const u32 end = ReadLe<u16>(data, offset + 2).value() & 0x7fffu;
    if (channel != 2 || first || end != kExpectedCue9End || file.size / disc::kSectorBytes < end * kSectorsPerCueUnit)
        throw std::runtime_error("unexpected scenario XA cue 9");
    return end * kSectorsPerCueUnit - kCueTailTrimSectors;
}

// Decode each interleaved XA channel with its own continuous predictor history.
// https://psx-spx.consoledev.net/cdromformat/
class XaDecoder {
public:
    void Append(const XaSector& sector) {
        if ((sector.coding & kXaCoding8BitFlag) != 0) throw std::runtime_error("unsupported 8-bit XA stream");
        const bool stereo = (sector.coding & 1) != 0;
        const u32 rate = (sector.coding & kXaCodingHalfRateFlag) != 0 ? kXaHalfSampleRate : kXaFullSampleRate;
        const auto data = ByteSpan{sector.data};
        for (usize i = 0; i < kXaSoundGroupsPerSector; ++i) {
            const auto group = data.subspan(i * kXaSoundGroupBytes, kXaSoundGroupBytes);
            for (usize j = 0; j < kXaBlocksPerGroup; j += stereo ? 2u : 1u) DecodePair(group, j, stereo, rate);
        }
    }

    AudioClip clip;

private:
    std::array<AdpcmHistory, 2> m_history{};
    u32 m_phase = 0;
    Vec2 m_previous{};

    f32 Sample(ByteSpan group, usize block, usize channel, usize index) {
        const u8 header = std::to_integer<u8>(group[kXaHeaderOffset + block]);
        const i32 packed = std::to_integer<i32>(group[kXaPayloadOffset + index * kXaWordsPerSampleRow + block / 2]);
        return m_history[channel].Decode((packed >> ((block % 2) * kXaNibbleBits)) & kXaNibbleMask,
                                         header & kXaFilterShiftMask);
    }

    void DecodePair(ByteSpan group, usize block, bool stereo, u32 rate) {
        for (usize i = 0; i < kXaSamplesPerBlock; ++i) {
            const f32 left = Sample(group, block, 0, i);
            const Vec2 pair{left, stereo ? Sample(group, block + 1, 1, i) : left};
            m_phase += clip.sample_rate;
            while (m_phase >= rate) {
                m_phase -= rate;
                const f32 t = 1.0f - static_cast<f32>(m_phase) / static_cast<f32>(clip.sample_rate);
                clip.pcm_interleaved.push_back(std::lerp(m_previous.x, pair.x, t));
                clip.pcm_interleaved.push_back(std::lerp(m_previous.y, pair.y, t));
            }
            m_previous = pair;
        }
    }
};

void DecodeFrames(ByteSpan raw, std::vector<RenderImage>& frames, f32& fps) {
    const auto movie = bof3::retail::ParseStr(raw);
    const auto& first = movie.Frames().front();
    const u64 pixels = static_cast<u64>(first.width) * first.height;
    if (pixels * movie.Frames().size() > kMovieRgbaBudgetBytes / kRgbaChannels)
        throw std::runtime_error("movie exceeds RGBA budget");
    frames.reserve(movie.Frames().size());
    for (usize i = 0; i < movie.Frames().size(); ++i) {
        RenderImage image{};
        image.width = first.width;
        image.height = first.height;
        image.rgba.resize(usize{first.width} * first.height * kRgbaChannels);
        if (const auto result = MdecDecoder::DecodeRgba8(movie.FrameBytes(i), first.width, first.height, image.rgba);
            !result) {
            throw std::runtime_error(std::string(result.error()));
        }
        frames.push_back(std::move(image));
    }
    // Two-speed CD playback transfers 150 sectors per second including audio.
    fps = static_cast<f32>(kCdDoubleSpeedSectorsPerSec) * static_cast<f32>(frames.size()) /
          static_cast<f32>(movie.Sectors().size());
}

} // namespace

void IndexStreams(const DiscSource& disc, std::vector<Track>& tracks) {
    for (const auto& file : disc.ListFiles(".str")) {
        std::array<bool, kXaChannelCount> channels{};
        bool video = false;
        Sectors(disc, file, [&](ByteSpan raw) {
            const auto sector = bof3::retail::ParseXa(raw);
            if ((sector.submode & kXaSubmodeVideoFlag) != 0) video = true;
            if ((sector.submode & kXaSubmodeAudioFlag) != 0) channels[sector.channel] = true;
        });
        if (video) {
            tracks.push_back({file.path, 0, 1, TrackKind::Movie});
            continue;
        }
        for (u32 channel = 0; channel < channels.size(); ++channel) {
            if (channels[channel] && (!video || channel == 1)) tracks.push_back({file.path, 0, channel, TrackKind::Xa});
        }
    }
}

AudioClip DecodeStream(const DiscSource& disc, const Track& track, std::vector<RenderImage>& frames, f32& fps) {
    auto file = disc.FindFile(track.path);
    if (!file) throw std::runtime_error("missing XA source");
    u32 duration = 0;
    if (track.path == "bin/sce_xa/s_xa00.str" && track.index == 2) {
        duration = GeneDuration(disc, *file);
        file->size = (track.index + duration) * static_cast<u32>(disc::kSectorBytes);
    }
    XaDecoder decoder;
    std::vector<byte> video;
    Sectors(disc, *file, [&](ByteSpan raw) {
        const auto sector = bof3::retail::ParseXa(raw);
        if (track.kind == TrackKind::Movie) video.insert(video.end(), raw.begin(), raw.end());
        if (sector.channel == track.index && (sector.submode & kXaSubmodeAudioFlag) != 0) decoder.Append(sector);
    });
    if (!video.empty()) DecodeFrames(video, frames, fps);
    if (duration) {
        const auto count =
            usize{duration} * decoder.clip.sample_rate * decoder.clip.channels / kCdDoubleSpeedSectorsPerSec;
        if (decoder.clip.pcm_interleaved.size() < count) throw std::runtime_error("truncated XA cue 9");
        decoder.clip.pcm_interleaved.resize(count);
    }
    return std::move(decoder.clip);
}

} // namespace bof3::importer
