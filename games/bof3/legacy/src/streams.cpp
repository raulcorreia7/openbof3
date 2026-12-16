#include "streams.hpp"

#include <content/retail/str.hpp>
#include <foundation/base/bytes.hpp>

#include "disc_layout.hpp"
#include "mdec.hpp"

#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace bof3::legacy {
namespace {

using content::retail::XaSector;
using engine::client::AudioClip;
using engine::sim::RenderImage;

// GAME + 0x12c98 calls the XA player with scenario cue 9. SLUS + 0xcd744
// advances a second word and changes channel at each high-bit boundary.
// The player ends 150 physical sectors before the following cue boundary.
u32 gene_duration(const DiscCueReader& disc, const DiscFileEntry& file) {
    using foundation::base::read_le;
    const auto exe = disc.read_file("slus_004.22");
    if (!exe) throw std::runtime_error(exe.error());
    const ByteSpan data{*exe};
    const auto number = read_le<u32>(data, 0xed230);
    if (!number || (file.lba != 0u && disc_sector(data, *number) != file.lba))
        throw std::runtime_error("scenario XA file mismatch");
    usize offset = 0xed9c4;
    u32 channel = 0;
    for (u32 cue = 0; cue < 9; ++cue) {
        if (read_le<u16>(data, offset).value() & 0x8000u) {
            ++channel;
            offset += 2;
        }
        offset += 2;
    }
    const u32 first = read_le<u16>(data, offset).value() & 0x7fffu;
    const u32 end = read_le<u16>(data, offset + 2).value() & 0x7fffu;
    if (channel != 2 || first || end != 90 || file.size / 2048 < end * 8)
        throw std::runtime_error("unexpected scenario XA cue 9");
    return end * 8 - 150;
}

// Decode each interleaved XA channel with its own continuous predictor history.
// https://psx-spx.consoledev.net/cdromformat/
class XaDecoder {
public:
    void append(const XaSector& sector) {
        if ((sector.coding & 0x10) != 0) throw std::runtime_error("unsupported 8-bit XA stream");
        const bool stereo = (sector.coding & 1) != 0;
        const u32 rate = (sector.coding & 4) != 0 ? 18900 : 37800;
        const auto data = ByteSpan{sector.data};
        for (usize i = 0; i < 18; ++i) {
            const auto group = data.subspan(i * 128, 128);
            for (usize j = 0; j < 8; j += stereo ? 2u : 1u) decode_pair(group, j, stereo, rate);
        }
    }

    AudioClip clip;

private:
    std::array<AdpcmHistory, 2> history_{};
    u32 phase_ = 0;
    Vec2 previous_{};

    f32 sample(ByteSpan group, usize block, usize channel, usize index) {
        const u8 header = std::to_integer<u8>(group[4 + block]);
        const i32 packed = std::to_integer<i32>(group[16 + index * 4 + block / 2]);
        return history_[channel].decode((packed >> ((block % 2) * 4)) & 15, header & 63);
    }

    void decode_pair(ByteSpan group, usize block, bool stereo, u32 rate) {
        for (usize i = 0; i < 28; ++i) {
            const f32 left = sample(group, block, 0, i);
            const Vec2 pair{left, stereo ? sample(group, block + 1, 1, i) : left};
            phase_ += clip.sample_rate;
            while (phase_ >= rate) {
                phase_ -= rate;
                const f32 t = 1.0f - static_cast<f32>(phase_) / static_cast<f32>(clip.sample_rate);
                clip.pcm_interleaved.push_back(std::lerp(previous_.x, pair.x, t));
                clip.pcm_interleaved.push_back(std::lerp(previous_.y, pair.y, t));
            }
            previous_ = pair;
        }
    }
};

void decode_frames(ByteSpan raw, std::vector<RenderImage>& frames, f32& fps) {
    const auto movie = content::retail::parse_str(raw);
    const auto& first = movie.frames().front();
    const u64 pixels = static_cast<u64>(first.width) * first.height;
    if (pixels * movie.frames().size() > 256u * 1024u * 1024u / 4u)
        throw std::runtime_error("movie exceeds RGBA budget");
    frames.reserve(movie.frames().size());
    for (usize i = 0; i < movie.frames().size(); ++i) {
        RenderImage image{};
        image.width = first.width;
        image.height = first.height;
        image.rgba.resize(usize{first.width} * first.height * 4u);
        if (const auto result = MdecDecoder::decode_rgba8(movie.frame_bytes(i), first.width, first.height, image.rgba);
            !result) {
            throw std::runtime_error(std::string(result.error()));
        }
        frames.push_back(std::move(image));
    }
    // Two-speed CD playback transfers 150 sectors per second including audio.
    fps = 150.0f * static_cast<f32>(frames.size()) / static_cast<f32>(movie.sectors().size());
}

} // namespace

void index_streams(const DiscCueReader& disc, std::vector<Track>& tracks) {
    for (const auto& file : disc.list_files(".str")) {
        std::array<bool, 256> channels{};
        bool video = false;
        sectors(disc, file, [&](ByteSpan raw) {
            const auto sector = content::retail::parse_xa(raw);
            if ((sector.submode & 2) != 0) video = true;
            if ((sector.submode & 4) != 0) channels[sector.channel] = true;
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

AudioClip decode_stream(const DiscCueReader& disc, const Track& track, std::vector<RenderImage>& frames, f32& fps) {
    auto file = disc.find_file(track.path);
    if (!file) throw std::runtime_error("missing XA source");
    u32 duration = 0;
    if (track.path == "bin/sce_xa/s_xa00.str" && track.index == 2) {
        duration = gene_duration(disc, *file);
        file->size = (track.index + duration) * 2048;
    }
    XaDecoder decoder;
    std::vector<byte> video;
    sectors(disc, *file, [&](ByteSpan raw) {
        const auto sector = content::retail::parse_xa(raw);
        if (track.kind == TrackKind::Movie) video.insert(video.end(), raw.begin(), raw.end());
        if (sector.channel == track.index && (sector.submode & 4) != 0) decoder.append(sector);
    });
    if (!video.empty()) decode_frames(video, frames, fps);
    if (duration) {
        const auto count = usize{duration} * decoder.clip.sample_rate * decoder.clip.channels / 150;
        if (decoder.clip.pcm_interleaved.size() < count) throw std::runtime_error("truncated XA cue 9");
        decoder.clip.pcm_interleaved.resize(count);
    }
    return std::move(decoder.clip);
}

} // namespace bof3::legacy
