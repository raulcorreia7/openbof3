#include <engine/core/utf8.hpp>
#include <engine/platform/paths.hpp>

#include <cstdlib>
#include <filesystem>

namespace platform {

core::Str DefaultUserDataDir(core::StrView app_name) {
    if (app_name.empty()) return {};
    const std::filesystem::path name = core::PathFromUtf8(app_name);
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg != nullptr && *xdg != '\0') {
        return core::PathToUtf8(core::PathFromUtf8(xdg) / name);
    }
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
        return core::PathToUtf8(core::PathFromUtf8(home) / ".local" / "share" / name);
    }
    return {};
}

} // namespace platform
