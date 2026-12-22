#pragma once

#include <bof3/compat/fixed_helpers.hpp>
#include <bof3/types.hpp>

#include <cmath>

namespace bof3::compat {

struct ManorTrigger {
    u32 scene{};
    u32 sub_step{};
    u32 warp_area{};
    f32 warp_x{};
    f32 warp_y{};
    u32 warp_facing{};
    u32 set_flag{};
    u32 message_id{0xffffu};
    bool blocks_step{};
    bool script_active{};

    constexpr bool operator==(const ManorTrigger&) const = default;
};

namespace detail {

constexpr void manor_area26_entry(i32 x, i32 y, u64 flags, ManorTrigger& out) noexcept {
    if (!flag_set(flags, 0x32u)) return;
    if (y != to_coord(8) || udiff(x, to_coord(52)) > static_cast<u32>(to_coord_half(1))) return;
    if (!flag_set(flags, 7u)) {
        out.scene = 8u;
        out.sub_step = 0u;
        out.warp_area = 26u;
        out.warp_x = 7.f;
        out.warp_y = 13.f;
        out.warp_facing = 0x80u;
    } else if (flag_set(flags, 0x34u) && !flag_set(flags, 0x35u)) {
        out.scene = 8u;
        out.sub_step = 5u;
        out.warp_area = 26u;
        out.warp_x = 7.f;
        out.warp_y = 13.f;
        out.warp_facing = 0x81u;
    }
}

constexpr bool manor_area26_patrol(u32 cell_type, i32 x, i32 y, u64 flags, ManorTrigger& out) noexcept {
    if (cell_type == 1u && flag_set(flags, 0x34u) && !flag_set(flags, 0x35u) && x >= to_coord(5) && x <= to_coord(9) &&
        y > to_coord(15)) {
        out.scene = 8u;
        out.sub_step = 6u;
        out.blocks_step = true;
        out.script_active = true;
        return true;
    }
    if (flag_set(flags, 7u) && !flag_set(flags, 0x34u) && (y == to_coord(50) || y == to_coord_half(50)) &&
        udiff(x, to_coord(29)) <= static_cast<u32>(to_coord(3))) {
        out.scene = 9u;
        out.sub_step = 0u;
        out.blocks_step = true;
        out.script_active = true;
        return true;
    }
    return false;
}

constexpr bool manor_area26_doors(i32 x, i32 y, u64 flags, ManorTrigger& out) noexcept {
    if ((x == to_coord(53) || x == to_coord_half(53)) && udiff(y, to_coord(76)) <= static_cast<u32>(to_coord_half(1))) {
        out.scene = 6u;
        out.sub_step = 0u;
        out.blocks_step = true;
        out.script_active = true;
        return true;
    }
    if ((y == to_coord(76) || y == to_coord_half(76)) && udiff(x, to_coord(37)) <= static_cast<u32>(to_coord_half(2))) {
        out.scene = 0x19u;
        out.sub_step = 0xfu;
        out.blocks_step = true;
        out.script_active = true;
        return true;
    }
    if (!flag_set(flags, 0x2fu) && udiff(x, to_coord(48)) <= static_cast<u32>(to_coord(2)) &&
        (y == to_coord(42) || y == to_coord_half(41))) {
        out.scene = 0x1au;
        out.sub_step = 5u;
        out.blocks_step = true;
        out.script_active = true;
        return true;
    }
    return false;
}

constexpr bool manor_area26_upper(u32 script_var1, i32 x, i32 y, u64 flags, ManorTrigger& out) noexcept {
    if (!flag_set(flags, 0x30u)) {
        if (udiff(x, to_coord(49)) <= static_cast<u32>(to_coord(1)) && (y == to_coord(37) || y == to_coord_half(36))) {
            out.scene = 0x1au;
            out.sub_step = 0xfu;
            out.blocks_step = true;
            out.script_active = true;
            return true;
        }
        if ((x == to_coord(59) || x == to_coord_half(59)) &&
            udiff(y, to_coord(38)) <= static_cast<u32>(to_coord_half(3))) {
            out.scene = 0x1au;
            out.sub_step = 0x14u;
            out.blocks_step = true;
            out.script_active = true;
            return true;
        }
    }
    if (flag_set(flags, 0x24u)) return false;
    if ((x != to_coord_half(41) && x != to_coord_half(42)) || udiff(y, to_coord(80)) > static_cast<u32>(to_coord(4))) {
        return false;
    }
    if ((script_var1 & 0xffu) == 0u) {
        out.scene = 0x18u;
        out.sub_step = flag_set(flags, 0x25u) ? 0xau : 0u;
        out.blocks_step = true;
        out.script_active = true;
        return true;
    }
    if ((script_var1 & 0xffu) == 1u) {
        out.scene = 0x18u;
        out.sub_step = 0x14u;
        out.blocks_step = true;
        out.script_active = true;
        return true;
    }
    return false;
}

constexpr bool manor_area27_early(u32 party_size, i32 x, i32 y, u64 flags, ManorTrigger& out) noexcept {
    if ((x == to_coord_half(39) || x == to_coord_half(40)) &&
        udiff(y, to_coord(37)) <= static_cast<u32>(to_coord_half(2))) {
        out = {0x1bu, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
        return true;
    }
    if (party_size == 2u && !flag_set(flags, 0xfu) && udiff(x, to_coord(27)) <= static_cast<u32>(to_coord_half(1)) &&
        y == to_coord_half(28)) {
        out = {0xau, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, false};
        return true;
    }
    if (!flag_set(flags, 0x10u) && udiff(x, to_coord_half(23)) <= static_cast<u32>(to_coord(1)) &&
        udiff(y, to_coord(37)) <= static_cast<u32>(to_coord_half(2))) {
        out = {0xau, 5u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
        return true;
    }
    return false;
}

constexpr bool manor_area27_late(i32 x, i32 y, u64 flags, ManorTrigger& out) noexcept {
    if (!flag_set(flags, 0x11u) && udiff(x, to_coord(9)) <= static_cast<u32>(to_coord_half(2)) &&
        udiff(y, to_coord(64)) <= static_cast<u32>(to_coord_half(1))) {
        out = {0xcu, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
        return true;
    }
    if (!flag_set(flags, 0x13u) && x == to_coord_half(13) && (fix_int_u(y) - 3u) < 2u) {
        out = {0xdu, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
        return true;
    }
    if (!flag_set(flags, 0x14u) && udiff(x, to_coord(57)) <= static_cast<u32>(to_coord_half(2)) &&
        udiff(y, to_coord(72)) <= static_cast<u32>(to_coord(1))) {
        out = {0xeu, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
        return true;
    }
    if (!flag_set(flags, 0x18u) && udiff(y, to_coord(52)) <= static_cast<u32>(to_coord_half(1)) &&
        x == to_coord_half(32)) {
        out = {0xfu, 0xau, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, false};
        return true;
    }
    return false;
}

constexpr bool manor_area3(i32 x, i32 y, u64 flags, ManorTrigger& out) noexcept {
    if (!flag_set(flags, 0x1fu) || flag_set(flags, 0x20u)) return false;
    if (udiff(x, to_coord_half(85)) > static_cast<u32>(to_coord(1))) return false;
    if (udiff(y, to_coord(28)) > static_cast<u32>(to_coord_half(1))) return false;
    out = {0x15u, 5u, 3u, 51.f, 20.f, 0x81u, 0u, 0xffffu, true, true};
    return true;
}

constexpr bool manor_area15(i32 x, i32 y, u64 flags, ManorTrigger& out) noexcept {
    if (flag_set(flags, 0x19u) || y <= to_coord(81)) return false;
    if (udiff(x, to_coord(54)) > static_cast<u32>(to_coord_half(1))) return false;
    out = {5u, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
    return true;
}

constexpr bool manor_area28(i32 x, i32 y, u64 flags, ManorTrigger& out) noexcept {
    if (flag_set(flags, 0x19u) || (x != to_coord(35) && x != to_coord_half(35))) return false;
    if (udiff(y, to_coord(95)) > static_cast<u32>(to_coord(1))) return false;
    out = {0x11u, 0u, 0u, 0.f, 0.f, 0u, 0u, 0xffffu, true, true};
    return true;
}

} // namespace detail

// Exact fixed-point port of SCENA02 Scene_CheckManorStep (0x801fd6f0).
constexpr ManorTrigger portable_manor_step_fixed(u32 area, u32 cell_type, u32 party_size, u32 script_var1, i32 x, i32 y,
                                                 u64 flags) {
    using namespace detail;
    ManorTrigger out{};

    if (area == 3u) {
        (void)manor_area3(x, y, flags, out);
        return out;
    }
    if (area == 15u) {
        (void)manor_area15(x, y, flags, out);
        return out;
    }
    if (area == 26u) {
        manor_area26_entry(x, y, flags, out);
        if (manor_area26_patrol(cell_type, x, y, flags, out)) return out;
        if (manor_area26_doors(x, y, flags, out)) return out;
        if (manor_area26_upper(script_var1, x, y, flags, out)) return out;
        return out;
    }
    if (area == 27u) {
        if (manor_area27_early(party_size, x, y, flags, out)) return out;
        if (manor_area27_late(x, y, flags, out)) return out;
        return out;
    }
    if (area == 28u) {
        (void)manor_area28(x, y, flags, out);
        return out;
    }
    return out;
}

constexpr ManorTrigger portable_manor_step(u32 area, u32 cell_type, u32 party_size, u32 script_var1, f32 x, f32 y,
                                           u64 flags) {
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0.f || y < 0.f || x >= 32768.f || y >= 32768.f) return {};
    return portable_manor_step_fixed(area, cell_type, party_size, script_var1, static_cast<i32>(x * 65536.f),
                                     static_cast<i32>(y * 65536.f), flags);
}

} // namespace bof3::compat
