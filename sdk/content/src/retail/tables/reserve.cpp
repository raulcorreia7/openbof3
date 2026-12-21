#include <content/retail/reserve.hpp>

#include <algorithm>
#include <stdexcept>

namespace content::retail {

bool is_reserve(std::span<const std::byte> bytes) {
    return std::ranges::all_of(bytes, [](std::byte b) { return b == std::byte{}; });
}

Reserve parse_reserve(std::span<const std::byte> bytes) {
    if (!is_reserve(bytes)) throw std::runtime_error("nonzero EMI reserve");
    return {bytes.size()};
}

std::vector<std::byte> encode_reserve(Reserve reserve) {
    return std::vector<std::byte>(reserve.size);
}

} // namespace content::retail
