#pragma once

#include <bof3/abi/types.h>
#include <bof3/psx/codecs.h>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <cstring>
#include <exception>
#include <limits>
#include <new>
#include <stdexcept>

namespace psx_codecs {

[[nodiscard]] inline bool HeaderOk(const bof3_abi_header_t* header, core::usize min_size) noexcept {
    if (header == nullptr || min_size > std::numeric_limits<core::u32>::max()) return false;
    return bof3_abi_header_compatible(header, BOF3_LEGACY_PSX_ABI_VERSION, static_cast<core::u32>(min_size)) == 1;
}

[[nodiscard]] inline bof3_abi_header_t MakeHeader(core::usize size) noexcept {
    if (size > std::numeric_limits<core::u32>::max()) return {0u, 0u};
    return {BOF3_LEGACY_PSX_ABI_VERSION, static_cast<core::u32>(size)};
}

[[nodiscard]] inline core::ByteSpan ToByteSpan(bof3_bytes_view_t view) noexcept {
    if (view.data == nullptr || view.size == 0u) return {};
    return {reinterpret_cast<const core::byte*>(view.data), view.size};
}

[[nodiscard]] inline core::StrView ToStrView(bof3_str_view_t view) noexcept {
    if (view.data == nullptr || view.size == 0u) return {};
    return {view.data, view.size};
}

[[nodiscard]] inline bool ValidView(bof3_bytes_view_t view) noexcept {
    return view.data != nullptr || view.size == 0u;
}

[[nodiscard]] inline bool ValidStrView(bof3_str_view_t view) noexcept {
    return view.data != nullptr || view.size == 0u;
}

[[nodiscard]] inline bool ValidMutView(bof3_mut_bytes_view_t view) noexcept {
    return view.data != nullptr || view.size == 0u;
}

[[nodiscard]] inline bof3_status_t CopySized(core::ByteSpan src, bof3_mut_bytes_view_t dst,
                                             core::usize* out_required) noexcept {
    *out_required = src.size();
    if (dst.data == nullptr || dst.size < src.size()) return BOF3_STATUS_BUFFER_TOO_SMALL;
    if (!src.empty()) std::memcpy(dst.data, src.data(), src.size());
    return BOF3_STATUS_OK;
}

[[nodiscard]] inline bof3_status_t ClassifyException(const std::exception& err) noexcept {
    if (dynamic_cast<const std::bad_alloc*>(&err) != nullptr) return BOF3_STATUS_OUT_OF_MEMORY;
    if (dynamic_cast<const std::invalid_argument*>(&err) != nullptr) return BOF3_STATUS_INVALID_ARGUMENT;
    if (dynamic_cast<const std::out_of_range*>(&err) != nullptr) return BOF3_STATUS_NOT_FOUND;
    return BOF3_STATUS_CORRUPT_DATA;
}

template <class Fn> [[nodiscard]] bof3_status_t GuardStatus(Fn&& fn) noexcept {
    try {
        return fn();
    } catch (const std::exception& err) {
        return ClassifyException(err);
    } catch (...) {
        return BOF3_STATUS_INTERNAL_ERROR;
    }
}

} // namespace psx_codecs
