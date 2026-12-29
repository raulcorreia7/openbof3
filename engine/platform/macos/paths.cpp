#include <engine/core/utf8.hpp>
#include <engine/platform/os.hpp>
#include <engine/platform/paths.hpp>

#include <cstdlib>
#include <filesystem>
#include <mach-o/dyld.h>
#include <string>

namespace platform {

core::Str DefaultUserDataDir(core::StrView app_name) {
    if (app_name.empty()) return {};
    const std::filesystem::path name = core::PathFromUtf8(app_name);
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
        return core::PathToUtf8(core::PathFromUtf8(home) / "Library" / "Application Support" / name);
    }
    return {};
}

namespace os {

core::Str ExecutableDir() {
    core::u32 size = 0u;
    (void)_NSGetExecutablePath(nullptr, &size);
    if (size == 0u) return {};
    std::string buf(size, '\0');
    if (_NSGetExecutablePath(buf.data(), &size) != 0) return {};
    std::error_code ec;
    const auto exe = std::filesystem::weakly_canonical(core::PathFromUtf8(buf.c_str()), ec);
    if (ec || exe.empty()) return {};
    return core::PathToUtf8(exe.parent_path());
}

} // namespace os
} // namespace platform
