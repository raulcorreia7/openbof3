#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace foundation::host {
std::string read_file(const std::filesystem::path& path, std::size_t limit);
void replace_file(const std::filesystem::path& path, std::string_view bytes);
}
