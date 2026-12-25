#pragma once

#include <bof3/assets/codecs/xa.hpp>
#include <bof3/assets/import/retail_adapter.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/sim/host_bridge.hpp>

#include "disc_index.hpp"

#include <algorithm>
#include <memory>
#include <stdexcept>

namespace bof3::assets::import {

// Iterates canonical 2336-byte Mode-2 subheader+payload sectors through io::Vfs / io::ByteSource.
template <class Visit> void Sectors(const DiscSource& source, const DiscFileEntry& file, Visit visit) {
    auto stream = source.OpenStream(file.path);
    if (!stream) return;
    const u64 stream_size = (*stream)->size();
    constexpr usize kSectorBytes = assets::codecs::xa::kSectorBytes;
    if (stream_size < kSectorBytes || stream_size % kSectorBytes != 0u) return;

    const u64 max_sectors = std::min<u64>(file.size / disc::kSectorBytes, stream_size / kSectorBytes);
    if (max_sectors == 0u) return;

    // 891 raw 2352-byte sectors fit within the 2 MiB bulk read cap in IsoMount (one pread per batch).
    constexpr u64 kChunkSectors = 891u;
    const auto chunk_cap = static_cast<usize>(std::min<u64>(max_sectors, kChunkSectors));
    auto buffer = std::make_unique_for_overwrite<byte[]>(chunk_cap * kSectorBytes);
    for (u64 i = 0u; i < max_sectors;) {
        const auto batch = static_cast<usize>(std::min<u64>(max_sectors - i, chunk_cap));
        if (!io::ReadExact(**stream, i * kSectorBytes, MutByteSpan{buffer.get(), batch * kSectorBytes}).has_value()) {
            throw std::runtime_error("short XA sector read");
        }
        for (usize s = 0u; s < batch; ++s) {
            visit(ByteSpan{buffer.get() + s * kSectorBytes, kSectorBytes});
        }
        i += batch;
    }
}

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

} // namespace bof3::assets::import
