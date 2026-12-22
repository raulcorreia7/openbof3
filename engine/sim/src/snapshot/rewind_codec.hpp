#pragma once

#include <engine/base/types.hpp>

#include <vector>

namespace sim::detail {

[[nodiscard]] bool rewind_compress(core::ByteSpan raw_bytes, std::vector<core::byte>& scratch,
                                   core::usize& out_size) noexcept;
[[nodiscard]] bool rewind_decompress(core::ByteSpan compressed, core::usize expected_raw_size,
                                     std::vector<core::byte>& out_bytes) noexcept;

} // namespace sim::detail
