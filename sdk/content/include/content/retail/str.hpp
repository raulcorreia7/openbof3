#pragma once

#include <content/retail/xa.hpp>
#include <foundation/base/scalars.hpp>

namespace content::retail {

using namespace foundation::scalars;

struct MovieFrame {
    u32 number, size;
    u16 width, height, code_count, quantization, version;
    usize first_sector;
    u16 chunks;
};

class Movie {
public:
    std::span<const XaSector> sectors() const { return sectors_; }
    std::span<const MovieFrame> frames() const { return frames_; }
    std::vector<std::byte> frame_bytes(usize index) const;

private:
    Movie() = default;
    friend Movie parse_str(std::span<const std::byte>);
    std::vector<XaSector> sectors_;
    std::vector<MovieFrame> frames_;
};

Movie parse_str(std::span<const std::byte> bytes);
std::vector<std::byte> encode_str(const Movie& movie);

} // namespace content::retail
