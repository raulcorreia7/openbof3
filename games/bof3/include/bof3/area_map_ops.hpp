#pragma once

#include <bof3/domain/field/camera_motion.hpp>
#include <bof3/domain/field/cell_grid.hpp>
#include <bof3/domain/field/layout.hpp>
#include <bof3/domain/field/scroll_routes.hpp>
#include <bof3/domain/state/record_io.hpp>

namespace bof3::area_map {

using namespace domain::field;

[[nodiscard]] inline i16 read_i16(const u8* ptr) noexcept {
    return domain::state::read_at<i16>(ptr);
}

[[nodiscard]] inline u16 read_u16(const u8* ptr) noexcept {
    return domain::state::read_at<u16>(ptr);
}

[[nodiscard]] inline i32 read_i32(const u8* ptr) noexcept {
    return domain::state::read_at<i32>(ptr);
}

[[nodiscard]] inline u32 read_u32(const u8* ptr) noexcept {
    return domain::state::read_at<u32>(ptr);
}

inline void write_i16(u8* ptr, i16 value) noexcept {
    domain::state::write_at<i16>(ptr, 0u, value);
}

inline void write_u16(u8* ptr, u16 value) noexcept {
    domain::state::write_at<u16>(ptr, 0u, value);
}

inline void write_i32(u8* ptr, i32 value) noexcept {
    domain::state::write_at<i32>(ptr, 0u, value);
}

inline void write_u32(u8* ptr, u32 value) noexcept {
    domain::state::write_at<u32>(ptr, 0u, value);
}

inline void write_ptr(u8* ptr, void* value) noexcept {
    domain::state::write_at<void*>(ptr, 0u, value);
}

[[nodiscard]] inline u8* read_u8_ptr(const u8* ptr) noexcept {
    return domain::state::read_at<u8*>(ptr);
}

} // namespace bof3::area_map
