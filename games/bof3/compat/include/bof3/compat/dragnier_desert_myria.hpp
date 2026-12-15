#pragma once

#include <cmath>
#include <cstdint>

namespace bof3::compat {

// Outcome of SCENA13 (Kombinat / Colony / Dragnier / Elder), SCENA14 (Desert of Death / Caer Xhan / Eden / Teepo),
// and SCENA15 (Myria Station / Visions / Myria Final Battle) step and arrive probes.
struct EndgameTrigger {
    unsigned scene = 0;
    unsigned sub_step = 0;
    unsigned set_flag = 0;
    unsigned setup_party = 0xff;
    unsigned script_var0 = 0;
    bool blocks_step = false;
    bool script_active = false;

    constexpr bool operator==(const EndgameTrigger&) const noexcept = default;
};

constexpr bool endgame_flag(std::uint64_t flags, unsigned bit) noexcept {
    return bit < 64u && ((flags >> bit) & 1u) != 0;
}

constexpr bool endgame_to_fixed(float coord, std::int32_t& out) noexcept {
    if (!std::isfinite(coord) || coord < 0.f || coord >= 32768.f) return false;
    out = static_cast<std::int32_t>(coord * 65536.f);
    return true;
}

// Portable implementation of SCENA13 Scene_Scenario13TestStepTrigger.
constexpr EndgameTrigger portable_dragnier_step(unsigned area_id, unsigned room, unsigned facing, unsigned leader_id,
                                                bool colony_event_45, float x, float y, std::uint64_t flags) noexcept {
    std::int32_t fx = 0;
    std::int32_t fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    const auto ix = static_cast<std::uint32_t>(fx >> 16);
    const auto iy = static_cast<std::uint32_t>(fy >> 16);
    constexpr std::int32_t half = 0x8000;

    if (area_id == 86u && room == 1u && !endgame_flag(flags, 14u) && fx == ((66 << 16) + half) && (iy - 58u) < 2u) {
        return {4u, 20u, 0u, 0xffu, 0u, true, true};
    }
    if (area_id == 112u && room == 4u && !endgame_flag(flags, 15u) && (ix - 54u) < 3u && (iy - 50u) < 4u &&
        facing != 0u && (facing - 6u) >= 2u) {
        return {4u, 0u, 0u, 0xffu, 0u, true, true};
    }
    if (area_id == 127u && room == 0u && fx == ((3 << 16) + half) && (iy - 6u) < 3u) {
        return {0u, 0u, 6u, 0xffu, 0u, false, false};
    }
    if (area_id == 143u) {
        if (room == 0u) {
            if (!endgame_flag(flags, 20u) && fx == ((59 << 16) + half) && (iy - 31u) < 4u) {
                return {6u, 20u, 0u, 0xffu, 0u, true, true};
            }
            if (endgame_flag(flags, 29u) && !endgame_flag(flags, 30u) && fx == ((59 << 16) + half) && (iy - 31u) < 4u) {
                return {8u, 5u, 0u, 0xffu, 0u, true, true};
            }
        }
        if (room == 1u && !endgame_flag(flags, 17u) && fx == ((66 << 16) + half) && (iy - 100u) < 3u) {
            return {6u, 0u, 0u, 0xffu, 0u, true, true};
        }
    }
    if (area_id == 144u && room == 2u && ix == 0x25u && (iy - 0x1du) < 2u) {
        const auto f_diff = static_cast<std::uint8_t>(facing - 6u);
        if ((f_diff < 2u || facing == 0u) && !endgame_flag(flags, 0x1bu)) {
            unsigned setup = 0xffu;
            if (!endgame_flag(flags, 0x18u)) {
                if (leader_id == 2u) setup = 1u;
            } else if (!endgame_flag(flags, 0x19u)) {
                if (leader_id == 8u)
                    setup = 4u;
                else if (leader_id == 5u)
                    setup = 3u;
                else
                    setup = 2u;
            } else if (!endgame_flag(flags, 0x1au)) {
                if (leader_id != 7u) setup = 5u;
            } else if (leader_id == 7u) {
                setup = 8u;
            }
            return {0u, 0u, 0u, setup, 1u, true, true};
        }
    }
    if (area_id == 145u && colony_event_45 && !endgame_flag(flags, 11u) && (ix - 10u) < 2u && (iy - 98u) < 3u &&
        (facing == 0u || (facing - 6u) < 2u)) {
        return {3u, 20u, 0u, 9u, 0u, true, false};
    }
    if (area_id == 151u && fx == ((20 << 16) + half) && (iy - 18u) < 9u) {
        return {8u, 4u, 0u, 0xffu, 0u, true, true};
    }
    if (area_id == 155u && room == 0u && !endgame_flag(flags, 2u) && fx == ((2 << 16) + half) && (iy - 48u) < 2u) {
        return {2u, 0u, 0u, 0xffu, 0u, true, true};
    }
    return {};
}

// Portable implementation of SCENA13 Scene_Scenario13TestArriveTrigger.
constexpr EndgameTrigger portable_dragnier_arrive(unsigned area_id, unsigned room, float x, float y,
                                                  std::uint64_t flags) noexcept {
    std::int32_t fx = 0;
    std::int32_t fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    const auto ix = static_cast<std::uint32_t>(fx >> 16);
    const auto iy = static_cast<std::uint32_t>(fy >> 16);

    if (area_id == 143u && room == 0u && endgame_flag(flags, 0x1cu) && !endgame_flag(flags, 0x1du) && ix == 0x2eu &&
        (iy - 0x1fu) < 4u) {
        return {8u, 0u, 0u, 0xffu, 0u, true, true};
    }
    if (area_id == 145u && room == 5u && !endgame_flag(flags, 0xau) && (ix - 0x40u) < 2u && iy == 0x6au) {
        return {0u, 0u, 0xau, 0xffu, 0u, false, false};
    }
    return {};
}

// Portable implementation of SCENA14 Scene_Scenario14TestStepTrigger.
constexpr EndgameTrigger portable_desert_step(unsigned area_id, unsigned room, bool on_oasis_sand_cell, float x,
                                              float y, std::uint64_t flags) noexcept {
    std::int32_t fx = 0;
    std::int32_t fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    const auto iy = static_cast<std::uint32_t>(fy >> 16);

    if (area_id == 148u && room == 4u && !endgame_flag(flags, 0x10u) && fx == 0x738000 && (iy - 0x36u) < 2u) {
        return {4u, 0u, 0u, 0xffu, 0u, true, true};
    }
    if (area_id == 191u && endgame_flag(flags, 5u) && on_oasis_sand_cell) {
        return {2u, 20u, 0u, 0xffu, 0u, true, true};
    }
    return {};
}

// Portable implementation of SCENA14 Scene_Scenario14TestArriveTrigger.
constexpr EndgameTrigger portable_desert_arrive(unsigned area_id, unsigned room, bool dream_event_7a, float x, float y,
                                                std::uint64_t flags) noexcept {
    std::int32_t fx = 0;
    std::int32_t fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    const auto ix = static_cast<std::uint32_t>(fx >> 16);
    const auto iy = static_cast<std::uint32_t>(fy >> 16);
    constexpr std::int32_t half = 0x8000;

    if (area_id == 141u) {
        if (room == 0u) {
            if (!endgame_flag(flags, 21u)) {
                if (fx < ((79 << 16) + half) && (iy - 7u) < 8u) return {7u, 0u, 0u, 0xffu, 0u, false, true};
            } else if (!endgame_flag(flags, 22u)) {
                if (fx < ((73 << 16) + half) && (iy - 9u) < 4u) return {7u, 1u, 0u, 0xffu, 0u, false, true};
            } else if (!endgame_flag(flags, 23u)) {
                if (fx < ((64 << 16) + half) && (iy - 9u) < 4u) return {7u, 2u, 0u, 0xffu, 0u, false, true};
            }
        }
        if (room == 1u && dream_event_7a) {
            if (!endgame_flag(flags, 25u)) {
                if (fx < ((57 << 16) + half) && (iy - 0x31u) < 4u) return {7u, 3u, 0u, 0xffu, 0u, false, true};
            } else if (!endgame_flag(flags, 26u)) {
                if (fx < ((45 << 16) + half) && (iy - 0x31u) < 4u) return {7u, 4u, 0u, 0xffu, 0u, false, true};
            }
        }
    }
    if (area_id == 142u) {
        if (room == 1u && !endgame_flag(flags, 28u) && fy < ((29 << 16) + half) && (ix - 0x13u) < 4u) {
            return {7u, 5u, 0u, 0xffu, 0u, false, true};
        }
        if (room == 3u && !endgame_flag(flags, 31u) && fx < ((44 << 16) + half) && (iy - 0x26u) < 4u) {
            return {7u, 10u, 0u, 0xffu, 0u, false, true};
        }
    }
    if (area_id == 148u && room == 0u && !endgame_flag(flags, 17u) && iy == 0x1cu && (ix - 0x12u) < 3u) {
        return {4u, 10u, 0u, 0xffu, 0u, true, true};
    }
    if (area_id == 172u && room == 0u && !endgame_flag(flags, 19u) && fx < ((11 << 16) + half) && (iy - 0x3fu) < 2u) {
        return {6u, 10u, 0u, 0xffu, 0u, false, true};
    }
    if (area_id == 191u && room == 0u && (ix - 0x1du) < 5u && (iy - 0x14u) < 2u && endgame_flag(flags, 8u) &&
        !endgame_flag(flags, 9u)) {
        return {2u, 0x1du, 0u, 0xffu, 0u, true, true};
    }
    return {};
}

// Portable implementation of SCENA15 Scene_Scenario15TestStepTrigger.
constexpr EndgameTrigger portable_myria_step(unsigned area_id, unsigned room, bool station_event_81, float x, float y,
                                             std::uint64_t flags) noexcept {
    std::int32_t fx = 0;
    std::int32_t fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    const auto ix = static_cast<std::int32_t>(fx >> 16);
    const auto iy = static_cast<std::uint32_t>(fy >> 16);
    constexpr std::int32_t half = 0x8000;

    if (area_id == 173u) {
        if (room == 1u && !endgame_flag(flags, 1u) && fy > (71 << 16)) {
            return {3u, 15u, 0u, 0xffu, 0u, false, true};
        }
        if (room == 2u && !station_event_81 && ix >= 45 && (iy - 120u) < 8u) {
            return {3u, 0u, 0u, 0xffu, 0u, false, true};
        }
    }
    if (area_id == 174u && room == 0u && fx == ((65 << 16) + half) && (iy - 34u) < 3u) {
        return {4u, 0u, 0u, 0xffu, 0u, true, true};
    }
    return {};
}

// Portable implementation of SCENA15 Scene_Scenario15TestArriveTrigger.
constexpr EndgameTrigger portable_myria_arrive(unsigned area_id, float x, float y, std::uint64_t flags) noexcept {
    std::int32_t fx = 0;
    std::int32_t fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    const auto ix = static_cast<std::uint32_t>(fx >> 16);
    const auto iy = static_cast<std::uint32_t>(fy >> 16);

    if (area_id == 174u) {
        if (!endgame_flag(flags, 2u)) {
            if (fx > 4456447 && (iy - 3u) < 2u) return {3u, 0x14u, 0u, 0xffu, 0u, false, true};
            return {};
        }
        if (!endgame_flag(flags, 4u)) {
            if (fx <= 5439488 && (iy - 0x2eu) < 3u) return {3u, 0x1eu, 0u, 0xffu, 0u, false, true};
            return {};
        }
        if (!endgame_flag(flags, 5u)) {
            if (fy <= 3801088 && (ix - 0x23u) < 4u) return {3u, 0x28u, 0u, 0xffu, 0u, false, true};
            return {};
        }
        if (fx == 3211264 && (iy - 0x27u) < 2u) {
            const bool all_friends = endgame_flag(flags, 12u) && endgame_flag(flags, 13u) && endgame_flag(flags, 14u) &&
                                     endgame_flag(flags, 15u) && endgame_flag(flags, 16u);
            return {5u, all_friends ? 5u : 0u, 0u, 0xffu, 0u, false, true};
        }
    }
    return {};
}

#ifdef BOF3_NATIVE_DRAGNIER_DESERT_MYRIA
extern "C" {
struct bof3_endgame_result {
    unsigned scene;
    unsigned sub_step;
    unsigned set_flag;
    unsigned setup_party;
    unsigned script_var0;
    int blocks_step;
    int script_active;
};

struct bof3_endgame_result bof3_compat_dragnier_step(unsigned area_id, unsigned room, unsigned facing,
                                                     unsigned leader_id, int colony_event_45, std::int32_t x,
                                                     std::int32_t y, std::uint64_t flags);
struct bof3_endgame_result bof3_compat_dragnier_arrive(unsigned area_id, unsigned room, std::int32_t x, std::int32_t y,
                                                       std::uint64_t flags);
struct bof3_endgame_result bof3_compat_desert_step(unsigned area_id, unsigned room, int on_oasis_sand_cell,
                                                   std::int32_t x, std::int32_t y, std::uint64_t flags);
struct bof3_endgame_result bof3_compat_desert_arrive(unsigned area_id, unsigned room, int dream_event_7a,
                                                     std::int32_t x, std::int32_t y, std::uint64_t flags);
struct bof3_endgame_result bof3_compat_myria_step(unsigned area_id, unsigned room, int station_event_81, std::int32_t x,
                                                  std::int32_t y, std::uint64_t flags);
struct bof3_endgame_result bof3_compat_myria_arrive(unsigned area_id, std::int32_t x, std::int32_t y,
                                                    std::uint64_t flags);
}

inline EndgameTrigger to_endgame_trigger(const bof3_endgame_result& raw) noexcept {
    return {raw.scene,       raw.sub_step,         raw.set_flag,          raw.setup_party,
            raw.script_var0, raw.blocks_step != 0, raw.script_active != 0};
}

inline EndgameTrigger dragnier_step(unsigned area_id, unsigned room, unsigned facing, unsigned leader_id,
                                    bool colony_event_45, float x, float y, std::uint64_t flags) noexcept {
    std::int32_t fx = 0;
    std::int32_t fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    return to_endgame_trigger(
        bof3_compat_dragnier_step(area_id, room, facing, leader_id, colony_event_45 ? 1 : 0, fx, fy, flags));
}

inline EndgameTrigger dragnier_arrive(unsigned area_id, unsigned room, float x, float y, std::uint64_t flags) noexcept {
    std::int32_t fx = 0;
    std::int32_t fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    return to_endgame_trigger(bof3_compat_dragnier_arrive(area_id, room, fx, fy, flags));
}

inline EndgameTrigger desert_step(unsigned area_id, unsigned room, bool on_oasis_sand_cell, float x, float y,
                                  std::uint64_t flags) noexcept {
    std::int32_t fx = 0;
    std::int32_t fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    return to_endgame_trigger(bof3_compat_desert_step(area_id, room, on_oasis_sand_cell ? 1 : 0, fx, fy, flags));
}

inline EndgameTrigger desert_arrive(unsigned area_id, unsigned room, bool dream_event_7a, float x, float y,
                                    std::uint64_t flags) noexcept {
    std::int32_t fx = 0;
    std::int32_t fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    return to_endgame_trigger(bof3_compat_desert_arrive(area_id, room, dream_event_7a ? 1 : 0, fx, fy, flags));
}

inline EndgameTrigger myria_step(unsigned area_id, unsigned room, bool station_event_81, float x, float y,
                                 std::uint64_t flags) noexcept {
    std::int32_t fx = 0;
    std::int32_t fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    return to_endgame_trigger(bof3_compat_myria_step(area_id, room, station_event_81 ? 1 : 0, fx, fy, flags));
}

inline EndgameTrigger myria_arrive(unsigned area_id, float x, float y, std::uint64_t flags) noexcept {
    std::int32_t fx = 0;
    std::int32_t fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    return to_endgame_trigger(bof3_compat_myria_arrive(area_id, fx, fy, flags));
}
#else
constexpr EndgameTrigger dragnier_step(unsigned area_id, unsigned room, unsigned facing, unsigned leader_id,
                                       bool colony_event_45, float x, float y, std::uint64_t flags) noexcept {
    return portable_dragnier_step(area_id, room, facing, leader_id, colony_event_45, x, y, flags);
}
constexpr EndgameTrigger dragnier_arrive(unsigned area_id, unsigned room, float x, float y,
                                         std::uint64_t flags) noexcept {
    return portable_dragnier_arrive(area_id, room, x, y, flags);
}
constexpr EndgameTrigger desert_step(unsigned area_id, unsigned room, bool on_oasis_sand_cell, float x, float y,
                                     std::uint64_t flags) noexcept {
    return portable_desert_step(area_id, room, on_oasis_sand_cell, x, y, flags);
}
constexpr EndgameTrigger desert_arrive(unsigned area_id, unsigned room, bool dream_event_7a, float x, float y,
                                       std::uint64_t flags) noexcept {
    return portable_desert_arrive(area_id, room, dream_event_7a, x, y, flags);
}
constexpr EndgameTrigger myria_step(unsigned area_id, unsigned room, bool station_event_81, float x, float y,
                                    std::uint64_t flags) noexcept {
    return portable_myria_step(area_id, room, station_event_81, x, y, flags);
}
constexpr EndgameTrigger myria_arrive(unsigned area_id, float x, float y, std::uint64_t flags) noexcept {
    return portable_myria_arrive(area_id, x, y, flags);
}
#endif

} // namespace bof3::compat
