#pragma once

#include <cmath>
#include <cstdint>

namespace bof3::compat {

struct ManorTrigger {
    unsigned scene{};
    unsigned sub_step{};
    unsigned warp_area{};
    float warp_x{};
    float warp_y{};
    unsigned warp_facing{};
    unsigned set_flag{};
    unsigned message_id{0xffffu};
    bool blocks_step{};
    bool script_active{};

    constexpr bool operator==(const ManorTrigger&) const = default;
};

namespace detail_mw {
constexpr std::int32_t to_coord(unsigned n) noexcept {
    return static_cast<std::int32_t>(n << 16u);
}
constexpr std::int32_t coord_half = 0x8000;
constexpr std::int32_t to_coord_half(unsigned n) noexcept {
    return to_coord(n) + coord_half;
}
constexpr std::uint32_t fix_int_u(std::int32_t v) noexcept {
    return static_cast<std::uint32_t>(v) >> 16u;
}
constexpr bool flag_set(std::uint64_t flags, unsigned bit) noexcept {
    return (flags & (std::uint64_t{1} << bit)) != 0;
}
constexpr std::uint32_t udiff(std::int32_t a, std::int32_t b) noexcept {
    return static_cast<std::uint32_t>(a - b);
}
} // namespace detail_mw

// Exact fixed-point port of SCENA02 Scene_CheckManorStep (0x801fd6f0).
constexpr ManorTrigger portable_manor_step_fixed(unsigned area, unsigned cell_type, unsigned party_size,
                                                 unsigned script_var1, std::int32_t x, std::int32_t y,
                                                 std::uint64_t flags) {
    using namespace detail_mw;
    ManorTrigger out{};

    if (area == 3u && flag_set(flags, 0x1fu) && !flag_set(flags, 0x20u) &&
        udiff(x, to_coord_half(85)) <= static_cast<std::uint32_t>(to_coord(1)) &&
        udiff(y, to_coord(28)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
        return {0x15u, 5u, 3u, 51.f, 20.f, 0x81u, 0u, 0xffffu, true, true};
    }
    if (area == 15u) {
        if (!flag_set(flags, 0x19u) && y > to_coord(81) &&
            udiff(x, to_coord(54)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
            return {5u, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
        }
    }
    if (area == 26u) {
        if (flag_set(flags, 0x32u)) {
            if (!flag_set(flags, 7u)) {
                if (y == to_coord(8) && udiff(x, to_coord(52)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
                    out.scene = 8u;
                    out.sub_step = 0u;
                    out.warp_area = 26u;
                    out.warp_x = 7.f;
                    out.warp_y = 13.f;
                    out.warp_facing = 0x80u;
                }
            } else if (flag_set(flags, 0x34u) && !flag_set(flags, 0x35u) && y == to_coord(8) &&
                       udiff(x, to_coord(52)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
                out.scene = 8u;
                out.sub_step = 5u;
                out.warp_area = 26u;
                out.warp_x = 7.f;
                out.warp_y = 13.f;
                out.warp_facing = 0x81u;
            }
        }
        if (cell_type == 1u && flag_set(flags, 0x34u) && !flag_set(flags, 0x35u) && x >= to_coord(5) &&
            x <= to_coord(9) && y > to_coord(15)) {
            out.scene = 8u;
            out.sub_step = 6u;
            out.blocks_step = true;
            out.script_active = true;
            return out;
        }
        if (flag_set(flags, 7u) && !flag_set(flags, 0x34u) && (y == to_coord(50) || y == to_coord_half(50)) &&
            udiff(x, to_coord(29)) <= static_cast<std::uint32_t>(to_coord(3))) {
            out.scene = 9u;
            out.sub_step = 0u;
            out.blocks_step = true;
            out.script_active = true;
            return out;
        }
        if ((x == to_coord(53) || x == to_coord_half(53)) &&
            udiff(y, to_coord(76)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
            out.scene = 6u;
            out.sub_step = 0u;
            out.blocks_step = true;
            out.script_active = true;
            return out;
        }
        if ((y == to_coord(76) || y == to_coord_half(76)) &&
            udiff(x, to_coord(37)) <= static_cast<std::uint32_t>(to_coord_half(2))) {
            out.scene = 0x19u;
            out.sub_step = 0xfu;
            out.blocks_step = true;
            out.script_active = true;
            return out;
        }
        if (!flag_set(flags, 0x2fu) && udiff(x, to_coord(48)) <= static_cast<std::uint32_t>(to_coord(2)) &&
            (y == to_coord(42) || y == to_coord_half(41))) {
            out.scene = 0x1au;
            out.sub_step = 5u;
            out.blocks_step = true;
            out.script_active = true;
            return out;
        }
        if (!flag_set(flags, 0x30u)) {
            if (udiff(x, to_coord(49)) <= static_cast<std::uint32_t>(to_coord(1)) &&
                (y == to_coord(37) || y == to_coord_half(36))) {
                out.scene = 0x1au;
                out.sub_step = 0xfu;
                out.blocks_step = true;
                out.script_active = true;
                return out;
            }
            if ((x == to_coord(59) || x == to_coord_half(59)) &&
                udiff(y, to_coord(38)) <= static_cast<std::uint32_t>(to_coord_half(3))) {
                out.scene = 0x1au;
                out.sub_step = 0x14u;
                out.blocks_step = true;
                out.script_active = true;
                return out;
            }
        }
        if (!flag_set(flags, 0x24u)) {
            if ((x == to_coord_half(41) || x == to_coord_half(42)) &&
                udiff(y, to_coord(80)) <= static_cast<std::uint32_t>(to_coord(4))) {
                if ((script_var1 & 0xffu) == 0u) {
                    out.scene = 0x18u;
                    out.sub_step = flag_set(flags, 0x25u) ? 0xau : 0u;
                    out.blocks_step = true;
                    out.script_active = true;
                    return out;
                }
                if ((script_var1 & 0xffu) == 1u) {
                    out.scene = 0x18u;
                    out.sub_step = 0x14u;
                    out.blocks_step = true;
                    out.script_active = true;
                    return out;
                }
            }
        }
    }
    if (area == 27u) {
        if ((x == to_coord_half(39) || x == to_coord_half(40)) &&
            udiff(y, to_coord(37)) <= static_cast<std::uint32_t>(to_coord_half(2))) {
            return {0x1bu, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
        }
        if (party_size == 2u && !flag_set(flags, 0xfu) &&
            udiff(x, to_coord(27)) <= static_cast<std::uint32_t>(to_coord_half(1)) && y == to_coord_half(28)) {
            return {0xau, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, false};
        }
        if (!flag_set(flags, 0x10u) && udiff(x, to_coord_half(23)) <= static_cast<std::uint32_t>(to_coord(1)) &&
            udiff(y, to_coord(37)) <= static_cast<std::uint32_t>(to_coord_half(2))) {
            return {0xau, 5u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
        }
        if (!flag_set(flags, 0x11u) && udiff(x, to_coord(9)) <= static_cast<std::uint32_t>(to_coord_half(2)) &&
            udiff(y, to_coord(64)) <= static_cast<std::uint32_t>(to_coord_half(1))) {
            return {0xcu, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
        }
        if (!flag_set(flags, 0x13u) && x == to_coord_half(13) && (fix_int_u(y) - 3u) < 2u) {
            return {0xdu, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
        }
        if (!flag_set(flags, 0x14u) && udiff(x, to_coord(57)) <= static_cast<std::uint32_t>(to_coord_half(2)) &&
            udiff(y, to_coord(72)) <= static_cast<std::uint32_t>(to_coord(1))) {
            return {0xeu, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
        }
        if (!flag_set(flags, 0x18u) && udiff(y, to_coord(52)) <= static_cast<std::uint32_t>(to_coord_half(1)) &&
            x == to_coord_half(32)) {
            return {0xfu, 0xau, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, false};
        }
    }
    if (area == 28u) {
        if (!flag_set(flags, 0x19u) && (x == to_coord(35) || x == to_coord_half(35)) &&
            udiff(y, to_coord(95)) <= static_cast<std::uint32_t>(to_coord(1))) {
            return {0x11u, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
        }
    }
    return out;
}

// Exact fixed-point port of SCENA03 Scene_CheckWyndiaStep (0x801fccd8).
constexpr ManorTrigger portable_wyndia_step_fixed(unsigned area, unsigned cell_type, std::int32_t x, std::int32_t y,
                                                  std::uint64_t flags) {
    using namespace detail_mw;
    switch (area) {
    case 37u:
        if (!flag_set(flags, 21u) && y == to_coord_half(65) && (fix_int_u(x) - 32u) < 4u) {
            return {4u, 5u, 0u, 0.f, 0.f, 0u, 0u, 51u, true, true};
        }
        break;
    case 41u:
        if (!flag_set(flags, 7u) && (fix_int_u(y) - 7u) < 2u && x == to_coord(92)) {
            return {3u, 10u, 0u, 0.f, 0.f, 0u, 7u, 0xffffu, true, false};
        }
        break;
    case 50u:
        if (flag_set(flags, 26u) && fix_int_u(x) == 21u && (fix_int_u(y) - 52u) < 2u) {
            return {5u, 16u, 0u, 0.f, 0.f, 0u, 0u, 31u, true, true};
        }
        break;
    case 51u:
        if (!flag_set(flags, 1u)) {
            if (!flag_set(flags, 0u) && (fix_int_u(x) - 2u) < 3u && y == to_coord(6)) {
                return {2u, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, false, false};
            }
            if (flag_set(flags, 0u) && (fix_int_u(x) - 3u) < 2u && y == to_coord(4)) {
                return {1u, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, false, false};
            }
        }
        break;
    case 69u:
        if (!flag_set(flags, 24u)) {
            if ((x == to_coord_half(58) && (fix_int_u(y) - 60u) < 2u) ||
                (y == to_coord_half(2) && (fix_int_u(x) - 31u) < 2u) ||
                (y == to_coord_half(76) && (fix_int_u(x) - 31u) < 2u)) {
                return {5u, 0u, 0u, 0.f, 0.f, 0u, 0u, 18u, true, true};
            }
        }
        break;
    case 99u:
        if (!flag_set(flags, 27u)) {
            if (cell_type == 2u && x == to_coord_half(10) && (fix_int_u(y) - 36u) < 2u) {
                return {6u, 5u, 0u, 0.f, 0.f, 0u, 0u, 12u, true, true};
            }
        } else if (cell_type == 3u && y == to_coord_half(11) && (fix_int_u(x) - 5u) < 2u) {
            if (!flag_set(flags, 28u)) {
                return {6u, 15u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
            }
            return {6u, 13u, 0u, 0.f, 0.f, 0u, 0u, 17u, true, true};
        }
        break;
    default:
        break;
    }
    return {};
}

// Exact fixed-point port of SCENA03 Scene_CheckWyndiaArrive (0x801fcdc4).
constexpr ManorTrigger portable_wyndia_arrive_fixed(unsigned area, std::int32_t x, std::int32_t y,
                                                    std::uint64_t flags) {
    using namespace detail_mw;
    if (area == 71u && !flag_set(flags, 30u) && y == to_coord(73) && (fix_int_u(x) - 14u) < 4u) {
        return {8u, 2u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
    }
    return {};
}

// Exact port of SCENA03 Scene_CheckWyndiaCell + g_SceneWyndiaCellTriggers + Scene_PromptBoumoreBurst.
constexpr ManorTrigger portable_wyndia_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing) {
    if ((area & 0xffffu) == 99u && (cell_x & 0xffu) == 35u && (cell_y & 0xffu) == 79u && (facing & 0xffu) == 1u) {
        return {7u, 0u, 0u, 0.f, 0.f, 0u, 0u, 25u, true, true};
    }
    return {};
}

constexpr ManorTrigger portable_manor_step(unsigned area, unsigned cell_type, unsigned party_size, unsigned script_var1,
                                           float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_manor_step_fixed(area, cell_type, party_size, script_var1, static_cast<std::int32_t>(x * 65536.f),
                                     static_cast<std::int32_t>(y * 65536.f), flags);
}

constexpr ManorTrigger portable_wyndia_step(unsigned area, unsigned cell_type, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_wyndia_step_fixed(area, cell_type, static_cast<std::int32_t>(x * 65536.f),
                                      static_cast<std::int32_t>(y * 65536.f), flags);
}

constexpr ManorTrigger portable_wyndia_arrive(unsigned area, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_wyndia_arrive_fixed(area, static_cast<std::int32_t>(x * 65536.f),
                                        static_cast<std::int32_t>(y * 65536.f), flags);
}

#ifdef COMPAT_NATIVE_MANOR_WYNDIA
struct NativeManorResult {
    unsigned scene;
    unsigned sub_step;
    unsigned warp_area;
    std::int32_t warp_x;
    std::int32_t warp_y;
    unsigned warp_facing;
    unsigned set_flag;
    unsigned message_id;
    unsigned blocked;
    unsigned script_active;
};

extern "C" NativeManorResult compat_manor_step(unsigned area, unsigned cell_type, unsigned party_size,
                                               unsigned script_var1, std::int32_t x, std::int32_t y,
                                               std::uint64_t flags);
extern "C" NativeManorResult compat_wyndia_step(unsigned area, unsigned cell_type, std::int32_t x, std::int32_t y,
                                                std::uint64_t flags);
extern "C" NativeManorResult compat_wyndia_arrive(unsigned area, std::int32_t x, std::int32_t y, std::uint64_t flags);
extern "C" NativeManorResult compat_wyndia_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing);

inline ManorTrigger unpack_manor_result(const NativeManorResult& r) noexcept {
    return {r.scene,
            r.sub_step,
            r.warp_area,
            static_cast<float>(r.warp_x) / 65536.f,
            static_cast<float>(r.warp_y) / 65536.f,
            r.warp_facing,
            r.set_flag,
            r.message_id,
            r.blocked != 0,
            r.script_active != 0};
}

inline ManorTrigger manor_step(unsigned area, unsigned cell_type, unsigned party_size, unsigned script_var1, float x,
                               float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return unpack_manor_result(compat_manor_step(area, cell_type, party_size, script_var1,
                                                 static_cast<std::int32_t>(x * 65536.f),
                                                 static_cast<std::int32_t>(y * 65536.f), flags));
}

inline ManorTrigger wyndia_step(unsigned area, unsigned cell_type, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return unpack_manor_result(compat_wyndia_step(area, cell_type, static_cast<std::int32_t>(x * 65536.f),
                                                  static_cast<std::int32_t>(y * 65536.f), flags));
}

inline ManorTrigger wyndia_arrive(unsigned area, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return unpack_manor_result(compat_wyndia_arrive(area, static_cast<std::int32_t>(x * 65536.f),
                                                    static_cast<std::int32_t>(y * 65536.f), flags));
}

inline ManorTrigger wyndia_cell(unsigned area, unsigned cell_x, unsigned cell_y, unsigned facing) {
    return unpack_manor_result(compat_wyndia_cell(area, cell_x, cell_y, facing));
}
#else
inline constexpr auto manor_step = portable_manor_step;
inline constexpr auto wyndia_step = portable_wyndia_step;
inline constexpr auto wyndia_arrive = portable_wyndia_arrive;
inline constexpr auto wyndia_cell = portable_wyndia_cell;
#endif

} // namespace bof3::compat
