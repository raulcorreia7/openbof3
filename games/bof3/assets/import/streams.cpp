#include "streams.hpp"

#include <bof3/assets/codecs/mdec.hpp>
#include <bof3/assets/codecs/str.hpp>
#include <bof3/assets/codecs/xa.hpp>
#include <engine/core/bytes.hpp>

#include "disc_layout.hpp"

#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace bof3::assets::import {
namespace {

using core::AudioClip;
using sim::RenderImage;

constexpr usize kGeneCueTableOffset = 0xed9c4u;
constexpr u16 kCueChannelBoundaryBit = 0x8000u;
constexpr u32 kGeneCueIndex = 9u;
constexpr u32 kExpectedCue9End = 90u;
constexpr u32 kSectorsPerCueUnit = 8u;
constexpr u32 kCueTailTrimSectors = 150u;
constexpr u32 kCdDoubleSpeedSectorsPerSec = 150u;
constexpr u64 kMovieRgbaBudgetBytes = 256u * 1024u * 1024u;
constexpr usize kRgbaChannels = assets::codecs::mdec::kRgbaChannels;
constexpr usize kXaChannelCount = 256u;
// PS1 CD-ROM XA interleaves up to 32 channels in fixed-stride cycles from sector 0;
// 64 sectors covers >= 2 full 32-channel cycles (~149 KiB max) while stopping immediately on video.
constexpr u64 kStreamIndexProbeSectors = 64u;
constexpr u64 kStreamIndexProbeChunkSectors = 16u;
constexpr f32 kPcmNorm = 32768.0f;

// GAME + 0x12c98 calls the XA player with scenario cue 9. SLUS + 0xcd744
// advances a second word and changes channel at each high-bit boundary.
// The player ends 150 physical sectors before the following cue boundary.
u32 GeneDuration(const DiscSource& disc, const DiscFileEntry& file) {
    using core::ReadLe;
    const auto exe = disc.ReadFileShared("slus_004.22");
    if (!exe) throw std::runtime_error(exe.error());
    const ByteSpan data{**exe};
    const auto number = ReadLe<u32>(data, 0xed230);
    if (!number || (file.lba != 0u && DiscSector(data, *number) != file.lba)) {
        throw std::runtime_error("scenario XA file mismatch");
    }
    usize offset = kGeneCueTableOffset;
    u32 channel = 0u;
    for (u32 cue = 0u; cue < kGeneCueIndex; ++cue) {
        if ((ReadLe<u16>(data, offset).value() & kCueChannelBoundaryBit) != 0u) {
            ++channel;
            offset += 2u;
        }
        offset += 2u;
    }
    const u32 first = ReadLe<u16>(data, offset).value() & 0x7fffu;
    const u32 end = ReadLe<u16>(data, offset + 2u).value() & 0x7fffu;
    if (channel != 2u || first != 0u || end != kExpectedCue9End ||
        file.size / disc::kSectorBytes < end * kSectorsPerCueUnit) {
        throw std::runtime_error("unexpected scenario XA cue 9");
    }
    return end * kSectorsPerCueUnit - kCueTailTrimSectors;
}

// Resamples decoded 16-bit XA PCM from 18.9/37.8 kHz into a 48 kHz float32 AudioClip.
struct XaClipResampler {
    assets::codecs::xa::PredictorState predictor{};
    AudioClip clip{};
    u32 phase = 0u;
    Vec2 previous{};
    usize expected_sectors = 0u;
    usize seen_sectors = 0u;
    usize first_sector_idx = 0u;
    bool reserved = false;

    void MaybeReserve(usize sector_idx, usize out_frames) {
        if (reserved || expected_sectors == 0u || out_frames == 0u) return;
        if (seen_sectors == 0u) {
            first_sector_idx = sector_idx;
            seen_sectors = 1u;
            return;
        }
        const usize stride = std::max<usize>(1u, sector_idx - first_sector_idx);
        const usize est_sectors = (expected_sectors + stride - 1u) / stride;
        const usize est_samples = est_sectors * out_frames * 2u;
        clip.pcm_interleaved.reserve(std::max(clip.pcm_interleaved.capacity(), est_samples));
        reserved = true;
    }

    void AppendSector(const assets::codecs::xa::Header& header, ByteSpan sector_2336, usize sector_idx = 0u) {
        std::array<i16, assets::codecs::xa::kMaxSectorSamples> pcm{};
        const auto count = assets::codecs::xa::DecodeSector(sector_2336, predictor, pcm);
        if (!count) throw std::runtime_error(std::string(count.error()));

        const u32 rate = header.SampleRateHz();
        const u32 out_rate = clip.sample_rate;
        const f32 inv_out_rate = 1.0f / static_cast<f32>(out_rate);
        constexpr f32 kInvPcmNorm = 1.0f / kPcmNorm;
        const bool stereo = header.IsStereo();
        const usize frames = stereo ? (*count / 2u) : *count;
        const auto out_frames = static_cast<usize>((u64{phase} + u64{frames} * out_rate) / rate);
        MaybeReserve(sector_idx, out_frames);
        const usize old_size = clip.pcm_interleaved.size();
        clip.pcm_interleaved.resize(old_size + out_frames * 2u);
        f32* dst = clip.pcm_interleaved.data() + old_size;
        Vec2 prev = previous;
        u32 cur_phase = phase;
        for (usize i = 0u; i < frames; ++i) {
            const f32 left = static_cast<f32>(stereo ? pcm[i * 2u] : pcm[i]) * kInvPcmNorm;
            const f32 right = stereo ? (static_cast<f32>(pcm[i * 2u + 1u]) * kInvPcmNorm) : left;
            const f32 dx = left - prev.x;
            const f32 dy = right - prev.y;
            cur_phase += out_rate;
            while (cur_phase >= rate) {
                cur_phase -= rate;
                const f32 t = 1.0f - static_cast<f32>(cur_phase) * inv_out_rate;
                dst[0] = prev.x + dx * t;
                dst[1] = prev.y + dy * t;
                dst += 2u;
            }
            prev = Vec2{left, right};
        }
        phase = cur_phase;
        previous = prev;
    }
};

} // namespace

void IndexStreams(const DiscSource& disc, std::vector<Track>& tracks) {
    for (const auto& file : disc.ListFiles(".str")) {
        std::array<bool, kXaChannelCount> channels{};
        bool video = false;
        SectorsBounded(disc, file, kStreamIndexProbeSectors, kStreamIndexProbeChunkSectors, [&](ByteSpan raw) -> bool {
            const auto header = assets::codecs::xa::ParseHeader(raw);
            if (!header) return true;
            if (header->IsVideo()) {
                video = true;
                return false;
            }
            if (header->IsAudio()) channels[header->channel] = true;
            return true;
        });
        if (video) {
            tracks.push_back({file.path, 0u, 1u, TrackKind::Movie});
            continue;
        }
        for (u32 channel = 0u; channel < channels.size(); ++channel) {
            if (channels[channel]) tracks.push_back({file.path, 0u, channel, TrackKind::Xa});
        }
    }
}

namespace {

void DecodeMovieStream(const DiscSource& disc, StrView path, u32 channel_index, XaClipResampler& resampler,
                       std::vector<RenderImage>& frames, f32& fps) {
    auto stream = disc.OpenStream(path);
    if (!stream) throw std::runtime_error(stream.error());

    assets::codecs::str::StreamDemuxer demux;
    demux.Reset(**stream);

    assets::codecs::str::VideoFrameView view{};
    u64 total_pixels = 0u;
    while (demux.NextFrame(view, [&](const assets::codecs::xa::Header& hdr, ByteSpan sec) {
        if (hdr.channel == channel_index) resampler.AppendSector(hdr, sec);
    })) {
        const u64 frame_pixels = u64{view.header.width} * view.header.height;
        total_pixels += frame_pixels;
        if (total_pixels > kMovieRgbaBudgetBytes / kRgbaChannels) {
            throw std::runtime_error("movie exceeds RGBA budget");
        }
        RenderImage image{};
        image.width = view.header.width;
        image.height = view.header.height;
        image.rgba.resize(static_cast<usize>(frame_pixels * kRgbaChannels));
        const auto decoded =
            assets::codecs::mdec::DecodeFrame(view.bitstream, view.header.width, view.header.height, image.rgba);
        if (!decoded) throw std::runtime_error(std::string(decoded.error()));
        frames.push_back(std::move(image));
    }
    if (demux.SectorsRead() > 0u) {
        fps = static_cast<f32>(kCdDoubleSpeedSectorsPerSec) * static_cast<f32>(frames.size()) /
              static_cast<f32>(demux.SectorsRead());
    }
}

} // namespace

AudioClip DecodeStream(const DiscSource& disc, const Track& track, std::vector<RenderImage>& frames, f32& fps) {
    auto file = disc.FindFile(track.path);
    if (!file) throw std::runtime_error("missing XA source");
    u32 duration = 0u;
    if (track.path == "bin/sce_xa/s_xa00.str" && track.index == 2u) {
        duration = GeneDuration(disc, *file);
        file->size = (track.index + duration) * static_cast<u32>(disc::kSectorBytes);
    }

    XaClipResampler resampler{};
    if (duration != 0u) {
        const usize count =
            usize{duration} * resampler.clip.sample_rate * resampler.clip.channels / kCdDoubleSpeedSectorsPerSec;
        resampler.clip.pcm_interleaved.reserve(count);
        resampler.reserved = true;
    } else if (track.kind != TrackKind::Movie) {
        resampler.expected_sectors = file->size / disc::kSectorBytes;
    }
    if (track.kind == TrackKind::Movie) {
        DecodeMovieStream(disc, file->path, track.index, resampler, frames, fps);
    } else {
        usize sector_idx = 0u;
        Sectors(disc, *file, [&](ByteSpan raw) {
            const auto header = assets::codecs::xa::ParseHeader(raw);
            if (!header) throw std::runtime_error(std::string(header.error()));
            if (header->channel == track.index && header->IsAudio()) {
                resampler.AppendSector(*header, raw, sector_idx);
            }
            ++sector_idx;
        });
    }

    if (duration != 0u) {
        const usize count =
            usize{duration} * resampler.clip.sample_rate * resampler.clip.channels / kCdDoubleSpeedSectorsPerSec;
        if (resampler.clip.pcm_interleaved.size() < count) throw std::runtime_error("truncated XA cue 9");
        resampler.clip.pcm_interleaved.resize(count);
    }
    return std::move(resampler.clip);
}

core::Opt<ResolvedMovieAsset> ResolveMovieAsset(const core::SemanticVfs* semantic_vfs, StrView movie_id,
                                                const DiscSource& disc, StrView retail_str_path,
                                                core::MovieResolveOptions options) {
    if (semantic_vfs != nullptr && !movie_id.empty()) {
        if (auto hit = semantic_vfs->Resolve(core::SemanticNamespace::Movies, movie_id, options)) {
            ResolvedMovieAsset out{};
            out.kind = ResolvedMovieAsset::SourceKind::SemanticWebm;
            out.path = hit->path;
            out.pack_id = hit->pack_id;
            out.semantic = std::move(*hit);
            return out;
        }
    }
    if (!retail_str_path.empty()) {
        if (const auto disc_file = disc.FindFile(retail_str_path)) {
            ResolvedMovieAsset out{};
            out.kind = ResolvedMovieAsset::SourceKind::RetailStr;
            out.path = disc_file->path;
            return out;
        }
    }
    return std::nullopt;
}

} // namespace bof3::assets::import
