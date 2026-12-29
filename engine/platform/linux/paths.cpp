#include <engine/core/utf8.hpp>
#include <engine/platform/os.hpp>

#include <filesystem>

namespace platform::os {

core::Str ExecutableDir() {
    std::error_code ec;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (ec || exe.empty()) return {};
    return core::PathToUtf8(exe.parent_path());
}

} // namespace platform::os
