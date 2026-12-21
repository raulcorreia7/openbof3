#pragma once

#include <bof3/legacy/retail_adapter.hpp>
#include <engine/sim/host_bridge.hpp>
#include <foundation/host/files.hpp>
#include <foundation/io/source.hpp>

#include "disc_index.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <span>
#include <stdexcept>

namespace bof3::legacy {

// XA callers consume the subheader and payload, without the 16-byte raw CD prefix.
template <class Read, class Visit> void read_sectors(u64 lba, u64 stride, u64 count, Read read, Visit& visit) {
    std::array<byte, 2336> sector{};
    for (u64 i = 0; i < count; ++i) {
        const auto offset = (lba + i) * stride + (stride - sector.size());
        if (!read(offset, sector)) throw std::runtime_error("short XA read");
        visit(ByteSpan{sector});
    }
}

template <class Visit> void sectors(const DiscSource& source, const DiscFileEntry& file, Visit visit) {
    const auto count = file.size / disc::sector_bytes;
    if (const auto path = source.host_path(file.path)) {
        const auto input = foundation::host::open_file_source(*path);
        if (input) {
            const auto layout = disc::stream_layout(**input);
            if (layout.has_xa()) {
                read_sectors(
                    0, layout.stride, std::min<u64>(count, (*input)->size() / layout.stride),
                    [&](u64 offset, MutByteSpan out) { return foundation::io::read_exact(**input, offset, out); },
                    visit);
                return;
            }
        }
        if (file.lba == 0) return;
    }

    if (source.has_raw_xa_sectors()) {
        read_sectors(
            file.lba, source.sector_size(), count,
            [&](u64 offset, MutByteSpan out) { return source.read_image(offset, out); }, visit);
    }
}

struct AdpcmHistory {
    i32 recent = 0;
    i32 older = 0;

    f32 decode(i32 nibble, u8 filter_shift) noexcept {
        constexpr std::array<i32, 5> a = {0, 60, 115, 98, 122};
        constexpr std::array<i32, 5> b = {0, 0, -52, -55, -60};
        const usize filter = static_cast<u32>(filter_shift) >> 4u;
        const auto scale = static_cast<i32>(4096u >> (static_cast<u32>(filter_shift) & 15u));
        const i32 sum = a[filter] * recent + b[filter] * older + 32;
        const i32 prediction = (sum < 0 ? sum - 63 : sum) / 64;
        older = recent;
        recent = std::clamp(prediction + (nibble >= 8 ? nibble - 16 : nibble) * scale, -32768, 32767);
        return static_cast<f32>(recent) / 32768.0f;
    }
};

enum class TrackKind : u8 { Music, Xa, Movie, Sample };

struct Track {
    Str path;
    u32 bank;
    u32 index;
    TrackKind kind;
};

Str opening_movie(const DiscSource& disc);
void index_streams(const DiscSource& disc, std::vector<Track>& tracks);
engine::audio::AudioClip decode_stream(const DiscSource& disc, const Track& track,
                                       std::vector<engine::sim::RenderImage>& frames, f32& fps);

} // namespace bof3::legacy
