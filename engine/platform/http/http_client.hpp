#pragma once

#include <engine/core/vfs/remote_stream.hpp>

namespace platform {

// Blocking HTTP/1.1 GET for plain HTTP origins. A missing range requests the full resource.
[[nodiscard]] core::Expected<io::HttpRangeResponse, io::ReadError>
HttpGet(core::StrView url, core::Opt<io::HttpByteRange> range = std::nullopt);

// Conditional HTTP/1.1 GET carrying optional Range, If-Match, and If-Range validators and capturing ETag.
[[nodiscard]] core::Expected<io::HttpRangeResponse, io::ReadError>
HttpGetConditional(core::StrView url, const io::HttpRequestOptions& req);

} // namespace platform
