#pragma once

#include <bof3/legacy/retail_adapter.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <array>
#include <fstream>
#include <stdexcept>

namespace bof3::legacy {

// ISO data reads discard the XA subheader, audio payload tail and channel number.
// A Mode 2 sector is 2352 bytes, including the 16-byte sync and address prefix.
template <class Visit> void sectors(const DiscCueReader& disc, const DiscFileEntry& file, Visit visit) {
    std::ifstream input(disc.bin_path(), std::ios::binary);
    input.seekg(static_cast<std::streamoff>(file.lba) * 2352);
    std::array<byte, 2352> raw{};
    for (u32 i = 0; i < file.size / 2048; ++i) {
        if (!input.read(reinterpret_cast<char*>(raw.data()), raw.size())) throw std::runtime_error("short XA read");
        visit(ByteSpan{raw}.subspan(16));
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

Str opening_movie(const DiscCueReader& disc);
void index_streams(const DiscCueReader& disc, std::vector<Track>& tracks);
engine::client::AudioClip decode_stream(const DiscCueReader& disc, const Track& track,
                                        std::vector<engine::sim::RenderImage>& frames, f32& fps);

} // namespace bof3::legacy
