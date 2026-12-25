#pragma once

#include <bof3/assets/codecs/xa.hpp>
#include <bof3/assets/import/retail_adapter.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/sim/host_bridge.hpp>

#include "disc_index.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace bof3::assets::import {

// Iterates canonical 2336-byte Mode-2 subheader+payload sectors through io::Vfs / io::ByteSource.
template <class Visit> void Sectors(const DiscSource& source, const DiscFileEntry& file, Visit visit) {
    auto stream = source.OpenStream(file.path);
    if (!stream) return;
    const u64 stream_size = (*stream)->size();
    if (stream_size < assets::codecs::xa::kSectorBytes || stream_size % assets::codecs::xa::kSectorBytes != 0u) return;

    const u64 max_sectors =
        std::min<u64>(file.size / disc::kSectorBytes, stream_size / assets::codecs::xa::kSectorBytes);
    std::array<byte, assets::codecs::xa::kSectorBytes> sector{};
    for (u64 i = 0u; i < max_sectors; ++i) {
        if (!io::ReadExact(**stream, i * assets::codecs::xa::kSectorBytes, sector).has_value()) {
            throw std::runtime_error("short XA sector read");
        }
        visit(ByteSpan{sector});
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
