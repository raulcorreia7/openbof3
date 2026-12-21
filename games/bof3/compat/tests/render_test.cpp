#include <bof3/compat/render.hpp>

#include <array>
#include <cstdint>
#include <iostream>
#include <vector>

#ifdef COMPAT_NATIVE_RENDER
extern "C" {
int compat_ripple_history();
std::uint32_t compat_native_area_palette_cycle(const std::uint32_t* records, std::uint32_t record_count,
                                               std::uint32_t frame_count, std::uint16_t* palette_dest_16x256);
void compat_native_area_palette_apply_tint(const std::uint16_t* src_12x256, std::uint16_t* dst_12x256,
                                           std::int32_t col_mask, std::int32_t row_mask, std::int32_t r, std::int32_t g,
                                           std::int32_t b);
}
#endif

namespace bof3::compat {

int run_render_tests() {
#ifdef COMPAT_NATIVE_RENDER
    if (!compat_ripple_history()) return 1;
#endif
    // 1. PS1 semi-transparency & STP decoding (including AREA075 ABR=2 0x8000 transparent boundary check).
    {
        // 0x0000 is always transparent regardless of semi/abr.
        for (std::uint32_t abr = 0; abr < 4u; ++abr) {
            const auto p0 = decode_ps1_tile_pixel(0x0000u, 128u, false, abr);
            const auto p1 = decode_ps1_tile_pixel(0x0000u, 128u, true, abr);
            if (p0.a != 0u || p1.a != 0u) return 1;
        }
        // 0x8000 (STP=1, RGB=0): opaque black when semi=0, translucent black when ABR=0,
        // and completely transparent (alpha=0) for ABR=1 (B+0), ABR=2 (B-0, AREA075!), ABR=3 (B+0.25*0).
        if (decode_ps1_tile_pixel(0x8000u, 128u, false, 2u).a != 255u) return 1;
        if (decode_ps1_tile_pixel(0x8000u, 128u, true, 0u).a != 128u) return 1;
        if (decode_ps1_tile_pixel(0x8000u, 128u, true, 1u).a != 0u) return 1;
        if (decode_ps1_tile_pixel(0x8000u, 128u, true, 2u).a != 0u) return 1;
        if (decode_ps1_tile_pixel(0x8000u, 128u, true, 3u).a != 0u) return 1;

        // Nonzero STP=1 ABR=1/2/3 preserve full RGB with alpha=255 for hardware GPU blend pipelines.
        constexpr std::uint16_t kTestColor = 0x8000u | (16u << 10) | (8u << 5) | 4u;
        for (std::uint32_t abr = 1u; abr <= 3u; ++abr) {
            const auto blended = decode_ps1_tile_pixel(kTestColor, 128u, true, abr);
            if (blended.a != 255u || blended.r == 0u || blended.g == 0u || blended.b == 0u) return 1;
        }

        // STP=0 pixel on semi-transparent polygon stays opaque!
        const auto solid = decode_ps1_tile_pixel(0x7FFFu, 128u, true, 2u);
        if (solid.a != 255u || solid.r != 255u || solid.g != 255u || solid.b != 255u) return 1;
    }

    // 2. Area_PaletteCycle exact parity with verbatim native C across all 48 frames of AREA075's 0x80 records!
    {
        // Exact AREA075 0x80 record layout: header = (0x80 << 24) | (word_count << 16) | period.
        const std::vector<std::uint32_t> records{
            // Record 1: 12 words (1 header + 11 operands), period 48 (0x30), cycling row 5 sub 1..6 -> (5, 0)
            (0x80u << 24u) | (12u << 16u) | 0x30u,
            0x00004001u,
            0x06051050u,
            0x0c052050u,
            0x12053050u,
            0x18054050u,
            0x1e055050u,
            0x24056050u,
            0x27055050u,
            0x2a054050u,
            0x2d053050u,
            0x30052050u,
            // Record 2: 8 words (1 header + 7 operands), period 48 (0x30), cycling row 6 sub 1..6 -> (6, 0)
            (0x80u << 24u) | (8u << 16u) | 0x30u,
            0x00004001u,
            0x08061060u,
            0x10062060u,
            0x18063060u,
            0x20064060u,
            0x28065060u,
            0x30066060u,
            // Terminator
            0u,
        };

        std::array<std::uint16_t, 16u * 256u> base_pal{};
        for (std::size_t i = 0; i < base_pal.size(); ++i) {
            base_pal[i] = static_cast<std::uint16_t>((i * 37u + 13u) & 0xFFFFu);
        }

        for (std::uint32_t frame = 0; frame < 96u; ++frame) {
            auto cpp_pal = base_pal;
            const bool cpp_pending = area_palette_cycle(records, frame, cpp_pal);
            if (!cpp_pending) {
                std::cerr << "area_palette_cycle returned false at frame " << frame << '\n';
                return 1;
            }
#ifdef COMPAT_NATIVE_RENDER
            auto native_pal = base_pal;
            const std::uint32_t native_pending = compat_native_area_palette_cycle(
                records.data(), static_cast<std::uint32_t>(records.size()), frame, native_pal.data());
            if ((native_pending != 0u) != cpp_pending || native_pal != cpp_pal) {
                std::cerr << "Area_PaletteCycle native mismatch at frame " << frame << '\n';
                return 1;
            }
#endif
        }
    }

    // 3. Area_PaletteApplyTint exact parity with verbatim native C across masks and negative/positive deltas!
    {
        std::array<std::uint16_t, 12u * 256u> src{};
        for (std::size_t i = 0; i < src.size(); ++i) {
            src[i] = static_cast<std::uint16_t>((i * 257u) & 0xFFFFu);
        }
        constexpr std::array<std::array<std::int32_t, 5>, 5> cases{{
            {0xFFFF, 0x0FFF, 0, 0, 0},
            {0xFFFF, 0x0FFF, -10, -5, 12},
            {0x5555, 0x0AAA, 31, -31, 4},
            {0x00FF, 0x0001, -1, 1, -20},
            {0x0000, 0x0FFF, 8, 8, 8},
        }};
        for (const auto& c : cases) {
            std::array<std::uint16_t, 12u * 256u> cpp_dst{};
            cpp_dst.fill(0x1234u);
            area_palette_apply_tint(src, cpp_dst, c[0], c[1], c[2], c[3], c[4]);
#ifdef COMPAT_NATIVE_RENDER
            std::array<std::uint16_t, 12u * 256u> native_dst{};
            native_dst.fill(0x1234u);
            compat_native_area_palette_apply_tint(src.data(), native_dst.data(), c[0], c[1], c[2], c[3], c[4]);
            if (native_dst != cpp_dst) {
                std::cerr << "Area_PaletteApplyTint native mismatch\n";
                return 1;
            }
#endif
        }
    }

    return 0;
}

} // namespace bof3::compat
