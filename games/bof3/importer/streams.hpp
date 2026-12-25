#pragma once

#include <bof3/importer/retail_adapter.hpp>
#include <engine/core/io/source.hpp>
#include <engine/core/platform/files.hpp>
#include <engine/sim/host_bridge.hpp>

#include "disc_index.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <span>
#include <stdexcept>

namespace bof3::importer {

// XA callers consume the subheader and payload, without the 16-byte raw CD prefix.
template <class Read, class Visit> void ReadSectors(u64 lba, u64 stride, u64 count, Read read, Visit& visit) {
    std::array<byte, disc::kMode2SectorStride> sector{};
    for (u64 i = 0; i < count; ++i) {
        const auto offset = (lba + i) * stride + (stride - sector.size());
        if (!read(offset, sector)) throw std::runtime_error("short XA read");
        visit(ByteSpan{sector});
    }
}

template <class Visit> void Sectors(const DiscSource& source, const DiscFileEntry& file, Visit visit) {
    const auto count = file.size / disc::kSectorBytes;
    if (const auto path = source.HostPath(file.path)) {
        const auto input = platform::OpenFileSource(*path);
        if (input) {
            const auto layout = disc::StreamLayout(**input);
            if (layout.HasXa()) {
                ReadSectors(
                    0, layout.stride, std::min<u64>(count, (*input)->size() / layout.stride),
                    [&](u64 offset, MutByteSpan out) { return io::ReadExact(**input, offset, out); }, visit);
                return;
            }
        }
        if (file.lba == 0) return;
    }

    if (source.HasRawXaSectors()) {
        ReadSectors(
            file.lba, source.SectorSize(), count,
            [&](u64 offset, MutByteSpan out) { return source.ReadImage(offset, out); }, visit);
    }
}

struct AdpcmHistory {
    i32 recent = 0;
    i32 older = 0;

    f32 Decode(i32 nibble, u8 filter_shift) noexcept {
        constexpr u32 kFilterShiftBits = 4u;
        constexpr u32 kShiftMask = 15u;
        constexpr u32 kBaseScale = 4096u;
        constexpr i32 kPredictionRound = 32;
        constexpr i32 kPredictionDivisor = 64;
        constexpr i32 kNibbleSignThreshold = 8;
        constexpr i32 kNibbleRange = 16;
        constexpr i32 kPcmMin = -32768;
        constexpr i32 kPcmMax = 32767;
        constexpr f32 kPcmNorm = 32768.0f;
        constexpr std::array<i32, 5> kA = {0, 60, 115, 98, 122};
        constexpr std::array<i32, 5> kB = {0, 0, -52, -55, -60};
        const usize filter = static_cast<u32>(filter_shift) >> kFilterShiftBits;
        const auto scale = static_cast<i32>(kBaseScale >> (static_cast<u32>(filter_shift) & kShiftMask));
        const i32 sum = kA[filter] * recent + kB[filter] * older + kPredictionRound;
        const i32 prediction = (sum < 0 ? sum - (kPredictionDivisor - 1) : sum) / kPredictionDivisor;
        older = recent;
        recent = std::clamp(prediction + (nibble >= kNibbleSignThreshold ? nibble - kNibbleRange : nibble) * scale,
                            kPcmMin, kPcmMax);
        return static_cast<f32>(recent) / kPcmNorm;
    }
};

enum class TrackKind : u8 { Music, Xa, Movie, Sample };

struct Track {
    Str path;
    u32 bank;
    u32 index;
    TrackKind kind;
};

Str OpeningMovie(const DiscSource& disc);
void IndexStreams(const DiscSource& disc, std::vector<Track>& tracks);
core::AudioClip DecodeStream(const DiscSource& disc, const Track& track, std::vector<sim::RenderImage>& frames,
                             f32& fps);

} // namespace bof3::importer
