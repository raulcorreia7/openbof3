#include "streams.hpp"

#include <content/retail/str.hpp>
#include <foundation/base/bytes.hpp>

#include <cmath>
#include <cstring>
#include <stdexcept>

#if defined(OPENBOF3_HAS_MOVIE)
extern "C" {
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}
#endif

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
    if (!number || read_le<u32>(data, 0xec444 + usize{*number} * 4) != file.lba)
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

#if defined(OPENBOF3_HAS_MOVIE)
template <typename T, void (*Free)(T**)> struct AvDeleter {
    void operator()(T* ptr) const { Free(&ptr); }
};

class MdecDecoder {
public:
    MdecDecoder(u16 width, u16 height) {
        const auto* codec = avcodec_find_decoder(AV_CODEC_ID_MDEC);
        if (!codec) throw std::runtime_error("MDEC codec unavailable");
        context_.reset(avcodec_alloc_context3(codec));
        if (!context_ || !packet_ || !frame_ || !rgba_ || !scale_) throw std::bad_alloc();
        context_->width = width;
        context_->height = height;
        context_->thread_count = 1;
        if (avcodec_open2(context_.get(), codec, nullptr) < 0) throw std::runtime_error("MDEC open failed");
    }

    RenderImage decode(ByteSpan bytes) {
        av_packet_unref(packet_.get());
        if (!std::in_range<int>(bytes.size()) || av_new_packet(packet_.get(), static_cast<int>(bytes.size())) < 0)
            throw std::runtime_error("MDEC packet allocation failed");
        std::memcpy(packet_->data, bytes.data(), bytes.size());
        if (avcodec_send_packet(context_.get(), packet_.get()) < 0 ||
            avcodec_receive_frame(context_.get(), frame_.get()) < 0)
            throw std::runtime_error("MDEC frame decode failed");

        // MDEC reports full-range 4:2:0 via the old JPEG pixel format.
        if (frame_->format == AV_PIX_FMT_YUVJ420P) {
            frame_->format = AV_PIX_FMT_YUV420P;
            frame_->color_range = AVCOL_RANGE_JPEG;
        }
        av_frame_unref(rgba_.get());
        rgba_->format = AV_PIX_FMT_RGBA;
        rgba_->width = frame_->width;
        rgba_->height = frame_->height;
        if (sws_scale_frame(scale_.get(), rgba_.get(), frame_.get()) < 0)
            throw std::runtime_error("MDEC color conversion failed");

        RenderImage image{};
        image.width = static_cast<u32>(rgba_->width);
        image.height = static_cast<u32>(rgba_->height);
        const usize stride = usize{image.width} * 4;
        image.rgba.resize(stride * image.height);
        for (usize y = 0; y < image.height; ++y) {
            const auto* row = rgba_->data[0] + static_cast<isize>(y) * rgba_->linesize[0];
            std::memcpy(image.rgba.data() + y * stride, row, stride);
        }
        return image;
    }

private:
    std::unique_ptr<AVCodecContext, AvDeleter<AVCodecContext, avcodec_free_context>> context_;
    std::unique_ptr<AVPacket, AvDeleter<AVPacket, av_packet_free>> packet_{av_packet_alloc()};
    std::unique_ptr<AVFrame, AvDeleter<AVFrame, av_frame_free>> frame_{av_frame_alloc()};
    std::unique_ptr<AVFrame, AvDeleter<AVFrame, av_frame_free>> rgba_{av_frame_alloc()};
    std::unique_ptr<SwsContext, AvDeleter<SwsContext, sws_free_context>> scale_{sws_alloc_context()};
};

void decode_frames(ByteSpan raw, std::vector<RenderImage>& frames, f32& fps) {
    const auto movie = content::retail::parse_str(raw);
    const auto& first = movie.frames().front();
    const u64 pixels = static_cast<u64>(first.width) * first.height;
    if (pixels * movie.frames().size() > 256u * 1024u * 1024u / 4u)
        throw std::runtime_error("movie exceeds RGBA budget");
    MdecDecoder decoder(first.width, first.height);
    frames.reserve(movie.frames().size());
    for (usize i = 0; i < movie.frames().size(); ++i) frames.push_back(decoder.decode(movie.frame_bytes(i)));
    // Two-speed CD playback transfers 150 sectors per second including audio.
    fps = 150.0f * static_cast<f32>(frames.size()) / static_cast<f32>(movie.sectors().size());
}
#endif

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
#if defined(OPENBOF3_HAS_MOVIE)
        if (video && avcodec_find_decoder(AV_CODEC_ID_MDEC)) {
            tracks.push_back({file.path, 0, 1, TrackKind::Movie});
            continue;
        }
#endif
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
#if defined(OPENBOF3_HAS_MOVIE)
    if (!video.empty()) decode_frames(video, frames, fps);
#else
    (void)frames;
    (void)fps;
#endif
    if (duration) {
        const auto count = usize{duration} * decoder.clip.sample_rate * decoder.clip.channels / 150;
        if (decoder.clip.pcm_interleaved.size() < count) throw std::runtime_error("truncated XA cue 9");
        decoder.clip.pcm_interleaved.resize(count);
    }
    return std::move(decoder.clip);
}

} // namespace bof3::legacy
