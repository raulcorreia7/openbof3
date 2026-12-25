#include <bof3/assets/formats/reserve.hpp>

#include <algorithm>
#include <stdexcept>

namespace bof3::assets::formats {

bool IsReserve(std::span<const std::byte> bytes) {
    return std::ranges::all_of(bytes, [](std::byte b) { return b == std::byte{}; });
}

Reserve ParseReserve(std::span<const std::byte> bytes) {
    if (!IsReserve(bytes)) throw std::runtime_error("nonzero EMI reserve");
    return {bytes.size()};
}

std::vector<std::byte> EncodeReserve(Reserve reserve) {
    return std::vector<std::byte>(reserve.size);
}

} // namespace bof3::assets::formats
