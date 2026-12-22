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

[[nodiscard]] bool IsValidBase64(StrView encoded) noexcept;
[[nodiscard]] Opt<std::vector<byte>> DecodeBase64(StrView encoded);
[[nodiscard]] bool IsValidPercentEncoding(StrView encoded) noexcept;
[[nodiscard]] Opt<std::vector<byte>> DecodePercentEncoded(StrView encoded);
[[nodiscard]] Opt<GLTFDataURIView> ParseGltfDataUri(StrView uri);

} // namespace core::detail
