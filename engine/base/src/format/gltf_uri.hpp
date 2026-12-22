#pragma once

#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

#include <vector>

namespace core::detail {

struct GLTFDataURIView {
    StrView media_type;
    StrView payload;
    bool base64 = false;
};

[[nodiscard]] bool is_valid_base64(StrView encoded) noexcept;
[[nodiscard]] Opt<std::vector<byte>> decode_base64(StrView encoded);
[[nodiscard]] bool is_valid_percent_encoding(StrView encoded) noexcept;
[[nodiscard]] Opt<std::vector<byte>> decode_percent_encoded(StrView encoded);
[[nodiscard]] Opt<GLTFDataURIView> parse_gltf_data_uri(StrView uri);

} // namespace core::detail
