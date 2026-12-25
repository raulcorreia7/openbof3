#pragma once

#include <engine/core/types.hpp>

#include <vector>

namespace sim::detail {

[[nodiscard]] bool RewindCompress(core::ByteSpan raw_bytes, std::vector<core::byte>& scratch,
                                  core::usize& out_size) noexcept;
[[nodiscard]] bool RewindDecompress(core::ByteSpan compressed, core::usize expected_raw_size,
                                    std::vector<core::byte>& out_bytes) noexcept;

} // namespace sim::detail
