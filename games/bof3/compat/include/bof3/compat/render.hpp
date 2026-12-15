#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace bof3::compat {

// Decoded RGBA8 pixel from a PS1 15-bit BGR555+STP palette color under Area_ApplyTileToQuad
// lighting and PS1 GPU semi-transparency (semi bit = desc>>15, ABR = (desc>>12)&3).
struct DecodedPixel {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 0;
};

[[nodiscard]] constexpr DecodedPixel decode_ps1_tile_pixel(std::uint16_t color, std::uint32_t light, bool semi,
                                                           std::uint32_t abr) noexcept {
    // PS1 GPU treats 0x0000 (STP=0, RGB=0) as unconditionally transparent.
    if (color == 0u) return {};
    const auto channel = [&](std::uint32_t shift) -> std::uint8_t {
        const std::uint32_t raw = (std::uint32_t{color} >> shift) & 31u;
        return static_cast<std::uint8_t>(std::min(255u, (raw * 255u * light) / (31u * 128u)));
    };
    const std::uint8_t r = channel(0u);
    const std::uint8_t g = channel(5u);
    const std::uint8_t b = channel(10u);
    const bool stp = (color & 0x8000u) != 0u;
    if (!semi || !stp) return {r, g, b, 255u};

    const std::uint8_t peak = std::max({r, g, b});
    switch (abr & 3u) {
    case 0u: // 0.5 * B + 0.5 * F
        return {r, g, b, 128u};
    case 1u: // B + F (additive): 0x8000 adds zero -> transparent
        if (peak == 0u) return {};
        return {r, g, b, peak};
    case 2u: // B - F (subtractive): 0x8000 subtracts zero -> transparent; nonzero F darkens background
        if (peak == 0u) return {};
        return {0u, 0u, 0u, peak};
    case 3u: // B + 0.25 * F (quarter additive): 0x8000 adds zero -> transparent
        if (peak == 0u) return {};
        return {r, g, b, static_cast<std::uint8_t>(peak / 4u)};
    default:
        return {r, g, b, 255u};
    }
}

// Native port of Area_PaletteCycle (src/engine/area/map/area_draw_parts.c).
// Operates on the full 16-row (16 x 256 u16) VRAM palette buffer g_GraphicsPaletteDest.
// Records are 32-bit words laid out identically to g_AreaMapBundle.record_list_offset.
inline bool area_palette_cycle(std::span<const std::uint32_t> records, std::uint32_t frame_count,
                               std::span<std::uint16_t> palette_dest) noexcept {
    bool pending = false;
    std::size_t pos = 0;
    while (pos < records.size() && records[pos] != 0u) {
        const std::uint32_t header = records[pos];
        const std::uint32_t type = header >> 24u;
        const std::uint32_t step_words = (header >> 16u) & 0xFFu;
        if (step_words == 0u || pos + step_words > records.size()) break;
        if (type == 0x80u) {
            const std::uint32_t period = header & 0xFFu;
            if (period != 0u) {
                const std::int32_t select = static_cast<std::int32_t>(frame_count % period) + 1;
                std::size_t cursor = pos + 1u;
                std::uint32_t entry = 0u;
                do {
                    if (cursor >= pos + step_words) break;
                    entry = records[cursor++];
                } while (static_cast<std::int32_t>(entry >> 24u) < select);
                const std::size_t dst_idx = (((entry >> 4u) & 0xFFu) << 8u) + ((entry & 0xFu) << 4u);
                const std::size_t src_idx = (((entry >> 16u) & 0xFFu) << 8u) + (((entry >> 12u) & 0xFu) << 4u);
                if (dst_idx + 16u <= palette_dest.size() && src_idx + 16u <= palette_dest.size()) {
                    for (std::size_t i = 0; i < 16u; ++i) palette_dest[dst_idx + i] = palette_dest[src_idx + i];
                    pending = true;
                }
            }
        }
        pos += step_words;
    }
    return pending;
}

// Native port of Area_PaletteApplyTint (src/engine/area/map/area_draw_parts.c).
// Shifts 12 palette planes (rows 3..14, each 256 u16 colors = 16 strips of 16 colors).
// Nonzero 5-bit channels are shifted by (red, green, blue) and clamped to 1..31; zero channels stay 0.
inline void area_palette_apply_tint(std::span<const std::uint16_t> src_arena, std::span<std::uint16_t> dst_arena,
                                    std::int32_t column_mask, std::int32_t row_mask, std::int32_t red,
                                    std::int32_t green, std::int32_t blue) noexcept {
    constexpr std::size_t kPlanes = 12u;
    constexpr std::size_t kRowColors = 256u;
    if (src_arena.size() < kPlanes * kRowColors || dst_arena.size() < kPlanes * kRowColors) return;
    for (std::size_t plane = 0; plane < kPlanes; ++plane) {
        if ((row_mask & 1) != 0) {
            const std::size_t base = plane * kRowColors;
            for (std::size_t strip = 0; strip < 16u; ++strip) {
                if (plane != 0u || (column_mask & 1) != 0) {
                    for (std::size_t c = 0; c < 16u; ++c) {
                        const std::uint16_t cell = src_arena[base + strip * 16u + c];
                        auto shift_ch = [](std::int32_t v, std::int32_t d) -> std::int32_t {
                            if (v == 0) return 0;
                            v += d;
                            if (v <= 0) return 1;
                            if (v >= 0x20) return 0x1F;
                            return v;
                        };
                        const auto r = static_cast<std::uint32_t>(shift_ch(cell & 0x1F, red));
                        const auto g = static_cast<std::uint32_t>(shift_ch((cell >> 5) & 0x1F, green));
                        const auto b = static_cast<std::uint32_t>(shift_ch((cell >> 10) & 0x1F, blue));
                        dst_arena[base + strip * 16u + c] =
                            static_cast<std::uint16_t>((cell & 0x8000u) | (b << 10u) | (g << 5u) | r);
                    }
                }
                column_mask /= 2;
            }
        }
        row_mask /= 2;
    }
}

} // namespace bof3::compat
