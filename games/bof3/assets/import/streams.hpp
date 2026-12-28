#pragma once

#include <bof3/assets/codecs/xa.hpp>
#include <bof3/assets/import/retail_adapter.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/sim/host_bridge.hpp>

#include "disc_index.hpp"

#include <algorithm>
#include <limits>
#include <memory>
#include <stdexcept>
#include <type_traits>

namespace bof3::assets::import {

// 891 raw 2352-byte sectors fit within the 2 MiB bulk read cap in IsoMount (one pread per batch).
inline constexpr u64 kDefaultStreamChunkSectors = 891u;

// Iterates up to max_sector_count canonical 2336-byte Mode-2 subheader+payload sectors through io::Vfs.
// If `visit(ByteSpan)` returns `bool`, returning `false` stops iteration immediately.
template <class Visit>
void SectorsBounded(const DiscSource& source, const DiscFileEntry& file, u64 max_sector_count, u64 chunk_sectors,
                    Visit visit) {
    auto stream = source.OpenStream(file.path);
    if (!stream) return;
    const u64 stream_size = (*stream)->size();
    constexpr usize kSectorBytes = assets::codecs::xa::kSectorBytes;
    if (stream_size < kSectorBytes || stream_size % kSectorBytes != 0u) return;

    const u64 available = std::min<u64>(file.size / disc::kSectorBytes, stream_size / kSectorBytes);
    const u64 max_sectors = std::min<u64>(available, max_sector_count);
    if (max_sectors == 0u) return;

    const u64 clamped_chunk = std::max<u64>(1u, chunk_sectors);
    const auto chunk_cap = static_cast<usize>(std::min<u64>(max_sectors, clamped_chunk));
    auto buffer = std::make_unique_for_overwrite<byte[]>(chunk_cap * kSectorBytes);
    for (u64 i = 0u; i < max_sectors;) {
        const auto batch = static_cast<usize>(std::min<u64>(max_sectors - i, chunk_cap));
        if (!io::ReadExact(**stream, i * kSectorBytes, MutByteSpan{buffer.get(), batch * kSectorBytes}).has_value()) {
            throw std::runtime_error("short XA sector read");
        }
        for (usize s = 0u; s < batch; ++s) {
            const ByteSpan sector{buffer.get() + s * kSectorBytes, kSectorBytes};
            if constexpr (std::is_convertible_v<decltype(visit(sector)), bool>) {
                if (!visit(sector)) return;
            } else {
                visit(sector);
            }
        }
        i += batch;
    }
}

// Iterates all canonical 2336-byte Mode-2 subheader+payload sectors through io::Vfs / io::ByteSource.
template <class Visit> void Sectors(const DiscSource& source, const DiscFileEntry& file, Visit visit) {
    SectorsBounded(source, file, std::numeric_limits<u64>::max(), kDefaultStreamChunkSectors, std::move(visit));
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

struct ResolvedMovieAsset {
    enum class SourceKind : u8 {
        SemanticWebm = 0,
        RetailStr,
    };

    SourceKind kind = SourceKind::RetailStr;
    Str path;
    Str pack_id;
    core::Opt<core::SemanticResolution> semantic;
};

// Probes assets/movies/<movie_id>.webm when AV1 capability is enabled, falling back cleanly
// to the retail .str / MDEC disc stream when AV1 is disabled or the semantic movie is absent.
[[nodiscard]] core::Opt<ResolvedMovieAsset> ResolveMovieAsset(const core::SemanticVfs* semantic_vfs, StrView movie_id,
                                                              const DiscSource& disc, StrView retail_str_path,
                                                              core::MovieResolveOptions options = {});

} // namespace bof3::assets::import
