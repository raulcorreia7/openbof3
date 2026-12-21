#include <content/retail/cells.hpp>

#include <stdexcept>

namespace content::retail {

CellGrid parse_cells(std::span<const std::byte> bytes) {
    CellGrid::Values values;
    if (bytes.size() != values.size() / 2) throw std::runtime_error("invalid area cell grid length");
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        auto pair = std::to_integer<std::uint8_t>(bytes[i]);
        values[2 * i] = pair & 15;
        values[2 * i + 1] = pair >> 4;
    }
    return {values};
}

std::vector<std::byte> encode_cells(const CellGrid& grid) {
    std::vector<std::byte> bytes(grid.values.size() / 2);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        auto low = grid.values[2 * i];
        auto high = grid.values[2 * i + 1];
        if (low > 15 || high > 15) throw std::runtime_error("cell value exceeds four bits");
        bytes[i] = static_cast<std::byte>(low | (high << 4));
    }
    return bytes;
}

} // namespace content::retail
