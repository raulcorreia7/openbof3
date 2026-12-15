#pragma once

#include <cmath>
#include <cstdint>

namespace bof3::compat {

struct TimeskipTrigger {
    unsigned scene{};
    unsigned sub_step{};
    unsigned set_flag{};
    unsigned message_id{0xffffu};
    bool blocks_step{};
    bool script_active{};

    constexpr bool operator==(const TimeskipTrigger&) const = default;
};

namespace detail_aaf {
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
} // namespace detail_aaf

// Exact fixed-point port of SCENA07 Scene_CheckAngelStep.
constexpr TimeskipTrigger portable_angel_step_fixed(unsigned area, unsigned facing, bool has_garr, std::int32_t x,
                                                    std::int32_t y, std::uint64_t flags) {
    using namespace detail_aaf;
    const auto f = static_cast<std::uint8_t>(facing & 0xffu);
    if (area == 74u && flag_set(flags, 4u) && !flag_set(flags, 7u) && x == to_coord_half(0x34u) &&
        (fix_int_u(y) - 0x13u) < 4u) {
        return {5u, 0u, 0u, 0xffffu, true, true};
    }
    if (area == 82u && (fix_int_u(y) - 0x3cu) < 5u && (fix_int_u(x) - 0x22u) < 4u) {
        if (!flag_set(flags, 4u) || !has_garr) {
            if (static_cast<std::uint32_t>(f - 5u) >= 2u && f != 4u) {
                return {0u, 0u, 0u, 0xffffu, true, true};
            }
        }
    }
    if (area == 85u && y == to_coord_half(0x1cu) && (fix_int_u(x) - 0x25u) < 2u && !flag_set(flags, 9u)) {
        return {6u, 5u, 0u, 2u, true, true};
    }
    if (area == 105u && f >= 2u && f != 2u && fix_int_u(y) >= 0x1eu) {
        return {8u, 0u, 0u, 1u, true, true};
    }
    if (area == 175u && flag_set(flags, 0u) && !flag_set(flags, 1u) && (fix_int_u(y) - 0x20u) < 5u &&
        (fix_int_u(x) - 0x18u) < 0x16u) {
        return {2u, 0u, 0u, 0xffffu, true, true};
    }
    return {};
}

// Exact fixed-point port of SCENA07 Scene_BeginGisshanFight.
constexpr TimeskipTrigger portable_gisshan_arrive_fixed(unsigned area, std::int32_t x, std::int32_t y,
                                                        std::uint64_t flags) {
    using namespace detail_aaf;
    if (area == 103u && !flag_set(flags, 3u) && y <= to_coord(32u) && (fix_int_u(x) - 74u) < 2u) {
        return {4u, 0u, 0u, 0xffffu, true, true};
    }
    return {};
}

// Exact fixed-point port of SCENA08 Scene_CheckAdultStep.
constexpr TimeskipTrigger portable_adult_step_fixed(unsigned area, std::int32_t x, std::int32_t y,
                                                    std::uint64_t flags) {
    using namespace detail_aaf;
    if (area == 1u && x == to_coord_half(51u) && (fix_int_u(y) - 39u) < 2u) {
        if (!flag_set(flags, 6u)) return {4u, 5u, 0u, 0xffffu, true, true};
        if (!flag_set(flags, 7u)) return {5u, 0u, 0u, 0xffffu, true, true};
    }
    if (area == 70u && x == to_coord_half(56u) && (fix_int_u(y) - 46u) < 4u) {
        return {0u, 0u, 22u, 0xffffu, false, false};
    }
    return {};
}

// Exact fixed-point port of SCENA08 Scene_CheckAdultArrive.
constexpr TimeskipTrigger portable_adult_arrive_fixed(unsigned area, unsigned facing, unsigned current_step,
                                                      std::int32_t x, std::int32_t y, std::uint64_t flags) {
    using namespace detail_aaf;
    const auto f = static_cast<std::uint8_t>(facing & 0xffu);
    if (area == 1u && !flag_set(flags, 5u) && (fix_int_u(x) - 0x1cu) < 2u && (fix_int_u(y) - 0x2bu) < 2u) {
        return {4u, 0u, 0u, 0xffffu, true, true};
    }
    if (area == 12u && flag_set(flags, 0xbu) && !flag_set(flags, 0xdu)) {
        if (x == to_coord(0x2fu) && y <= to_coord(0x1fu) && current_step != 8u) {
            return {8u, 10u, 0u, 0xffffu, true, true};
        }
        unsigned flag = 0u;
        if (x == to_coord(0x1bu) && y == to_coord(0x11u) && !flag_set(flags, 0x18u)) flag = 0x18u;
        if (x == to_coord(0x16u) && y == to_coord(0x0du) && !flag_set(flags, 0x19u)) flag = 0x19u;
        if (x == to_coord(0x11u) && y == to_coord(0x13u) && !flag_set(flags, 0x1au)) flag = 0x1au;
        if (x == to_coord(7u) && y == to_coord(0x13u)) {
            return {8u, 20u, flag, 0xffffu, true, true};
        }
        if (flag) return {current_step, 0u, flag, 0xffffu, false, false};
    }
    if (area == 13u && !flag_set(flags, 0x10u) && flag_set(flags, 0xfu) && y <= to_coord_half(3u) &&
        (fix_int_u(x) - 0x1cu) < 2u) {
        return {9u, 5u, 0u, 0xffffu, true, true};
    }
    if (area == 35u && !flag_set(flags, 8u) && (fix_int_u(x) - 0x45u) < 3u && (fix_int_u(y) - 0x37u) < 3u && f != 6u &&
        f != 7u && f != 0u) {
        return {6u, 0u, 0u, 0xffffu, true, true};
    }
    if (area == 43u && flag_set(flags, 0x14u) && !flag_set(flags, 0x15u) && y >= to_coord(0xfu) &&
        (fix_int_u(x) - 0x20u) < 6u) {
        return {0xbu, 0u, 0u, 0xffffu, true, true};
    }
    return {current_step, 0u, 0u, 0xffffu, false, false};
}

// Exact fixed-point port of SCENA09 Scene_Scenario9TestStepTrigger.
constexpr TimeskipTrigger portable_factory_step_fixed(unsigned area, unsigned cell_type, unsigned facing,
                                                      unsigned leader_id, std::int32_t x, std::int32_t y,
                                                      std::uint64_t flags) {
    using namespace detail_aaf;
    const auto f = static_cast<std::uint8_t>(facing & 0xffu);
    if (area == 37u && flag_set(flags, 0x2eu) && !flag_set(flags, 0x38u) &&
        udiff(x, to_coord(32u)) <= static_cast<std::uint32_t>(to_coord_half(3u)) &&
        udiff(y, to_coord(65u)) <= static_cast<std::uint32_t>(coord_half)) {
        return {0xfu, 0xfu, 0u, 0xffffu, true, true};
    }
    if (area == 39u && (x == to_coord(49u) || x == to_coord_half(49u)) &&
        udiff(y, to_coord(39u)) <= static_cast<std::uint32_t>(to_coord_half(2u))) {
        return {0xfu, 0x1eu, 0u, 0xffffu, true, true};
    }
    if (area == 41u && flag_set(flags, 0x38u) && !flag_set(flags, 0x23u)) {
        if ((x == to_coord(64u) || x <= to_coord_half(64u)) &&
            udiff(y, to_coord(39u)) <= static_cast<std::uint32_t>(to_coord_half(1u))) {
            return {0xfu, 0x64u, 0u, 0xffffu, true, true};
        }
        if (udiff(x, to_coord(72u)) <= static_cast<std::uint32_t>(to_coord_half(3u)) &&
            (y == to_coord(37u) || y == to_coord_half(37u))) {
            return {0xfu, 0x64u, 0u, 0xffffu, true, true};
        }
        if ((x == to_coord(4u) || x == to_coord_half(3u)) &&
            udiff(y, to_coord(2u)) <= static_cast<std::uint32_t>(to_coord_half(1u))) {
            return {0xfu, 0x64u, 0u, 0xffffu, true, true};
        }
    }
    if (area == 46u && flag_set(flags, 0x23u) && !flag_set(flags, 0x24u) &&
        udiff(x, to_coord(15u)) <= static_cast<std::uint32_t>(to_coord_half(1u)) &&
        (y == to_coord(34u) || y == to_coord_half(34u))) {
        return {0x10u, 0u, 0u, 0xffffu, true, true};
    }
    if (area == 49u) {
        if (!flag_set(flags, 2u)) {
            if (udiff(x, to_coord_half(38u)) <= static_cast<std::uint32_t>(to_coord(5u)) &&
                udiff(y, to_coord(43u)) <= static_cast<std::uint32_t>(to_coord_half(4u))) {
                return {2u, 0u, 0x25u, 0xffffu, true, true};
            }
        } else if (!flag_set(flags, 4u) && udiff(x, to_coord(41u)) <= static_cast<std::uint32_t>(to_coord_half(2u)) &&
                   udiff(y, to_coord(92u)) <= static_cast<std::uint32_t>(coord_half)) {
            return {2u, 0xau, 0u, 0xffffu, true, true};
        }
        if (flag_set(flags, 0x1eu) && !flag_set(flags, 0x2eu) &&
            udiff(x, to_coord(78u)) <= static_cast<std::uint32_t>(coord_half) &&
            udiff(y, to_coord(34u)) <= static_cast<std::uint32_t>(to_coord_half(3u))) {
            return {0xeu, 0u, 0u, 0xffffu, true, true};
        }
    }
    if (area == 59u && flag_set(flags, 0x3au)) {
        if (!flag_set(flags, 0x22u)) {
            if (udiff(x, to_coord(71u)) <= static_cast<std::uint32_t>(to_coord_half(2u)) &&
                udiff(y, to_coord(9u)) <= static_cast<std::uint32_t>(to_coord_half(1u))) {
                return {0xfu, 0x82u, 0u, 0xffffu, true, true};
            }
        } else if (!flag_set(flags, 0x23u) && udiff(x, to_coord(41u)) <= static_cast<std::uint32_t>(coord_half) &&
                   udiff(y, to_coord(17u)) <= static_cast<std::uint32_t>(to_coord_half(7u))) {
            return {0xfu, 0x8cu, 0u, 0xffffu, true, true};
        }
    }
    if (area == 119u) {
        if (flag_set(flags, 0x3du) && !flag_set(flags, 0x15u) &&
            udiff(x, to_coord(66u)) <= static_cast<std::uint32_t>(to_coord_half(2u)) &&
            udiff(y, to_coord(60u)) <= static_cast<std::uint32_t>(to_coord_half(2u))) {
            return {8u, 0x14u, 0x15u, 0xffffu, true, true};
        }
        if (flag_set(flags, 0x3du) && !flag_set(flags, 0x16u) &&
            udiff(x, to_coord(66u)) <= static_cast<std::uint32_t>(to_coord_half(2u)) &&
            udiff(y, to_coord(65u)) <= static_cast<std::uint32_t>(to_coord_half(2u))) {
            return {8u, 0x19u, 0u, 0xffffu, true, true};
        }
        if (!flag_set(flags, 0x1eu)) {
            if (udiff(x, to_coord(10u)) <= static_cast<std::uint32_t>(coord_half) &&
                udiff(y, to_coord(2u)) <= static_cast<std::uint32_t>(to_coord(1u))) {
                return {9u, 0u, 0u, 0xffffu, true, true};
            }
        } else if (!flag_set(flags, 0x2cu) && udiff(x, to_coord(6u)) <= static_cast<std::uint32_t>(coord_half) &&
                   udiff(y, to_coord(2u)) <= static_cast<std::uint32_t>(to_coord(1u))) {
            return {9u, 0x1eu, 0u, 0xffffu, true, true};
        }
    }
    if (area == 82u && cell_type == 0u) {
        if (flag_set(flags, 0x20u) && !flag_set(flags, 0x21u) && (fix_int_u(y) - 0x40u) < 5u &&
            (fix_int_u(x) - 0x22u) < 4u) {
            return {0xbu, 0x1eu, 0x21u, 0xffffu, true, true};
        }
        if ((fix_int_u(y) - 0x3cu) < 5u && (fix_int_u(x) - 0x22u) < 4u && f != 5u && f != 6u && f != 4u) {
            if (leader_id != 2u) {
                if (!flag_set(flags, 0x20u) || flag_set(flags, 0x21u)) {
                    return {0u, 0u, 0u, 0xffffu, true, true};
                }
            } else if (!flag_set(flags, 0x20u)) {
                return {0xbu, 0u, 0u, 0xffffu, true, true};
            }
        }
    }
    return {};
}

constexpr TimeskipTrigger portable_angel_step(unsigned area, unsigned facing, bool has_garr, float x, float y,
                                              std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_angel_step_fixed(area, facing, has_garr, static_cast<std::int32_t>(x * 65536.f),
                                     static_cast<std::int32_t>(y * 65536.f), flags);
}

constexpr TimeskipTrigger portable_gisshan_arrive(unsigned area, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_gisshan_arrive_fixed(area, static_cast<std::int32_t>(x * 65536.f),
                                         static_cast<std::int32_t>(y * 65536.f), flags);
}

constexpr TimeskipTrigger portable_adult_step(unsigned area, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_adult_step_fixed(area, static_cast<std::int32_t>(x * 65536.f),
                                     static_cast<std::int32_t>(y * 65536.f), flags);
}

constexpr TimeskipTrigger portable_adult_arrive(unsigned area, unsigned facing, unsigned current_step, float x, float y,
                                                std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f)
        return {current_step, 0u, 0u, 0xffffu, false, false};
    return portable_adult_arrive_fixed(area, facing, current_step, static_cast<std::int32_t>(x * 65536.f),
                                       static_cast<std::int32_t>(y * 65536.f), flags);
}

constexpr TimeskipTrigger portable_factory_step(unsigned area, unsigned cell_type, unsigned facing, unsigned leader_id,
                                                float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_factory_step_fixed(area, cell_type, facing, leader_id, static_cast<std::int32_t>(x * 65536.f),
                                       static_cast<std::int32_t>(y * 65536.f), flags);
}

#ifdef COMPAT_NATIVE_ANGEL_ADULT_FACTORY
struct NativeTimeskipResult {
    unsigned scene;
    unsigned sub_step;
    unsigned set_flag;
    unsigned message_id;
    unsigned blocked;
    unsigned script_active;
};

extern "C" NativeTimeskipResult compat_angel_step(unsigned area, unsigned facing, unsigned has_garr, std::int32_t x,
                                                  std::int32_t y, std::uint64_t flags);
extern "C" NativeTimeskipResult compat_gisshan_arrive(unsigned area, std::int32_t x, std::int32_t y,
                                                      std::uint64_t flags);
extern "C" NativeTimeskipResult compat_adult_step(unsigned area, std::int32_t x, std::int32_t y, std::uint64_t flags);
extern "C" NativeTimeskipResult compat_adult_arrive(unsigned area, unsigned facing, unsigned current_step,
                                                    std::int32_t x, std::int32_t y, std::uint64_t flags);
extern "C" NativeTimeskipResult compat_factory_step(unsigned area, unsigned cell_type, unsigned facing,
                                                    unsigned leader_id, std::int32_t x, std::int32_t y,
                                                    std::uint64_t flags);

inline TimeskipTrigger unpack_timeskip(const NativeTimeskipResult& r) noexcept {
    return {r.scene, r.sub_step, r.set_flag, r.message_id, r.blocked != 0, r.script_active != 0};
}

inline TimeskipTrigger angel_step(unsigned area, unsigned facing, bool has_garr, float x, float y,
                                  std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return unpack_timeskip(compat_angel_step(area, facing, has_garr ? 1u : 0u, static_cast<std::int32_t>(x * 65536.f),
                                             static_cast<std::int32_t>(y * 65536.f), flags));
}

inline TimeskipTrigger gisshan_arrive(unsigned area, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return unpack_timeskip(compat_gisshan_arrive(area, static_cast<std::int32_t>(x * 65536.f),
                                                 static_cast<std::int32_t>(y * 65536.f), flags));
}

inline TimeskipTrigger adult_step(unsigned area, float x, float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return unpack_timeskip(
        compat_adult_step(area, static_cast<std::int32_t>(x * 65536.f), static_cast<std::int32_t>(y * 65536.f), flags));
}

inline TimeskipTrigger adult_arrive(unsigned area, unsigned facing, unsigned current_step, float x, float y,
                                    std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f)
        return {current_step, 0u, 0u, 0xffffu, false, false};
    return unpack_timeskip(compat_adult_arrive(area, facing, current_step, static_cast<std::int32_t>(x * 65536.f),
                                               static_cast<std::int32_t>(y * 65536.f), flags));
}

inline TimeskipTrigger factory_step(unsigned area, unsigned cell_type, unsigned facing, unsigned leader_id, float x,
                                    float y, std::uint64_t flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return unpack_timeskip(compat_factory_step(area, cell_type, facing, leader_id,
                                               static_cast<std::int32_t>(x * 65536.f),
                                               static_cast<std::int32_t>(y * 65536.f), flags));
}
#else
inline constexpr auto angel_step = portable_angel_step;
inline constexpr auto gisshan_arrive = portable_gisshan_arrive;
inline constexpr auto adult_step = portable_adult_step;
inline constexpr auto adult_arrive = portable_adult_arrive;
inline constexpr auto factory_step = portable_factory_step;
#endif

} // namespace bof3::compat
