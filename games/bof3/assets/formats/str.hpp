#pragma once

#include <bof3/assets/formats/xa.hpp>
#include <engine/core/scalars.hpp>

namespace bof3::assets::formats {

using ::core::u16;
using ::core::u32;
using ::core::usize;
struct MovieFrame {
    u32 number, size;
    u16 width, height, code_count, quantization, version;
    usize first_sector;
    u16 chunks;
};

class Movie {
public:
    std::span<const XaSector> Sectors() const { return m_sectors; }
    std::span<const MovieFrame> Frames() const { return m_frames; }
    std::vector<std::byte> FrameBytes(usize index) const;

private:
    Movie() = default;
    friend Movie ParseStr(std::span<const std::byte>);
    std::vector<XaSector> m_sectors;
    std::vector<MovieFrame> m_frames;
};

Movie ParseStr(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeStr(const Movie& movie);

} // namespace bof3::assets::formats
