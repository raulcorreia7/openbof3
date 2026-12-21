#pragma once

#include <content/retail/xa.hpp>

namespace content::retail {

struct MovieFrame {
    std::uint32_t number, size;
    std::uint16_t width, height, code_count, quantization, version;
    std::size_t first_sector;
    std::uint16_t chunks;
};

class Movie {
public:
    std::span<const XaSector> sectors() const { return sectors_; }
    std::span<const MovieFrame> frames() const { return frames_; }
    std::vector<std::byte> frame_bytes(std::size_t index) const;

private:
    Movie() = default;
    friend Movie parse_str(std::span<const std::byte>);
    std::vector<XaSector> sectors_;
    std::vector<MovieFrame> frames_;
};

Movie parse_str(std::span<const std::byte> bytes);
std::vector<std::byte> encode_str(const Movie& movie);

} // namespace content::retail
