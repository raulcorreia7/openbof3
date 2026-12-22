#pragma once

#include <bof3/types.hpp>

#include <array>

namespace bof3::domain::world {

using RotTransFn = void (*)(const i16*, i32*, i64*);

inline constexpr i16 kWorldProjectionOrigin = 0x4000;
inline constexpr i32 kWorldProjectionScale = 1000;

inline void project_world_point(const i32* world_pos, const i16* screen_xy, i16* out_xy, RotTransFn rot_trans) {
    const std::array<i16, 4u> rot{
        static_cast<i16>((world_pos[0] >> 9) - kWorldProjectionOrigin),
        static_cast<i16>((world_pos[1] >> 9) - kWorldProjectionOrigin),
        static_cast<i16>(-static_cast<i16>(static_cast<u32>(world_pos[2]) >> 16) / 2),
        0,
    };
    std::array<i32, 4u> projected{};
    i64 flag = 0;
    rot_trans(rot.data(), projected.data(), &flag);
    if (projected[2] == 0) {
        out_xy[0] = 0;
        out_xy[1] = 0;
        return;
    }
    out_xy[0] = static_cast<i16>((screen_xy[0] * kWorldProjectionScale) / projected[2]);
    out_xy[1] = static_cast<i16>((screen_xy[1] * kWorldProjectionScale) / projected[2]);
}

} // namespace bof3::domain::world
