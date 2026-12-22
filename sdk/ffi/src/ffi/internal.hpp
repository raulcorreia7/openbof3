#pragma once

#include <engine/base/scalars.hpp>
#include <openbof/ffi.h>

#include <cstddef>
#include <span>
#include <stdexcept>

namespace openbof::ffi_detail {

[[nodiscard]] inline std::span<const std::byte> as_const_bytes(const core::u8* data, core::usize len) noexcept {
    return {reinterpret_cast<const std::byte*>(data), len};
}

[[nodiscard]] inline std::span<std::byte> as_mut_bytes(core::u8* data, core::usize len) noexcept {
    return {reinterpret_cast<std::byte*>(data), len};
}

template <typename Fn> openbof_status_t guard(Fn&& fn) noexcept {
    try {
        return fn();
    } catch (const std::invalid_argument&) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    } catch (const std::out_of_range&) {
        return OPENBOF_STATUS_OUT_OF_RANGE;
    } catch (const std::runtime_error&) {
        return OPENBOF_STATUS_INVALID_FORMAT;
    } catch (...) {
        return OPENBOF_STATUS_INTERNAL_ERROR;
    }
}

} // namespace openbof::ffi_detail
