#include <bof3/assets/formats/cells.hpp>

#include <stdexcept>

namespace bof3::assets::formats {
namespace {

constexpr u8 kCellNibbleMask = 0x0Fu;
constexpr u32 kCellNibbleBits = 4u;

} // namespace

CellGrid ParseCells(std::span<const std::byte> bytes) {
    CellGrid::Values values;
    if (bytes.size() != values.size() / 2) throw std::runtime_error("invalid area cell grid length");
    for (usize i = 0; i < bytes.size(); ++i) {
        auto pair = std::to_integer<u8>(bytes[i]);
        values[2 * i] = pair & kCellNibbleMask;
        values[2 * i + 1] = pair >> kCellNibbleBits;
    }
    return {values};
}

std::vector<std::byte> EncodeCells(const CellGrid& grid) {
    std::vector<std::byte> bytes(grid.values.size() / 2);
    for (usize i = 0; i < bytes.size(); ++i) {
        auto low = grid.values[2 * i];
        auto high = grid.values[2 * i + 1];
        if (low > kCellNibbleMask || high > kCellNibbleMask) throw std::runtime_error("cell value exceeds four bits");
        bytes[i] = static_cast<std::byte>(low | (high << kCellNibbleBits));
    }
    return bytes;
}

} // namespace bof3::assets::formats
