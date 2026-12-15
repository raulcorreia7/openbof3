#pragma once

#include <bof3/legacy/retail_adapter.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <system_error>

namespace bof3::legacy {

// Stream 2336-byte XA sectors (8-byte subheader + 2328 payload/ECC) from either raw
// MODE2/2352 or MODE2/2336 disc images or raw-extracted host .str/.xa files.
// Cooked 2048-byte ISOs and cooked .str files lack XA subheaders and yield no sectors.
template <class Visit> void sectors(const DiscCueReader& disc, const DiscFileEntry& file, Visit visit) {
    constexpr std::array<byte, 12> kCdSync = {byte{0x00}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
                                              byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x00}};
    if (const auto hp = disc.host_path(file.path)) {
        std::error_code ec;
        const u64 phys_size = std::filesystem::file_size(*hp, ec);
        std::ifstream input(*hp, std::ios::binary);
        std::array<byte, 12> hdr{};
        if (!ec && input && input.read(reinterpret_cast<char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()))) {
            u64 stride = 0u;
            usize xa_off = 0u;
            if (phys_size >= 2352u && phys_size % 2352u == 0u && std::memcmp(hdr.data(), kCdSync.data(), 12u) == 0) {
                stride = 2352u;
                xa_off = 16u;
            } else if (phys_size >= 2336u && phys_size % 2336u == 0u &&
                       std::memcmp(hdr.data(), hdr.data() + 4u, 4u) == 0) {
                stride = 2336u;
                xa_off = 0u;
            }
            if (stride != 0u) {
                input.seekg(0, std::ios::beg);
                std::array<byte, 2352> raw{};
                const u64 count = std::min<u64>(file.size / 2048u, phys_size / stride);
                for (u64 i = 0; i < count; ++i) {
                    if (!input.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(stride)))
                        throw std::runtime_error("short XA read");
                    visit(ByteSpan{raw.data() + xa_off, 2336u});
                }
                return;
            }
        }
        if (!disc.has_image() || !disc.has_raw_xa_sectors() || file.lba == 0u) return;
    }

    if (!disc.has_image() || !disc.has_raw_xa_sectors() || file.size < 2048u) return;
    const u64 stride = disc.sector_size();
    const usize xa_off = stride == 2352u ? 16u : 0u;
    std::ifstream input(disc.bin_path(), std::ios::binary);
    input.seekg(static_cast<std::streamoff>(u64{file.lba} * stride));
    std::array<byte, 2352> raw{};
    for (u32 i = 0; i < file.size / 2048u; ++i) {
        if (!input.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(stride)))
            throw std::runtime_error("short XA read");
        visit(ByteSpan{raw.data() + xa_off, 2336u});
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
