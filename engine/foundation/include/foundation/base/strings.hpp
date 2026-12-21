#pragma once

#include <string>
#include <string_view>

namespace foundation::types {

// UTF-8 bytes. Only Str owns the storage.
using Str = std::string;
using StrView = std::string_view;

} // namespace foundation::types
