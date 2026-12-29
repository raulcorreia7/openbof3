#include <engine/core/utf8.hpp>
#include <engine/platform/os.hpp>
#include <engine/platform/paths.hpp>

#include <cstdlib>
#include <filesystem>

namespace platform {

core::Str DefaultUserDataDir(core::StrView app_name) {
    if (app_name.empty()) return {};
    const std::filesystem::path name = core::PathFromUtf8(app_name);
    for (const char* env_key : {"XDG_DATA_HOME", "HOME", "TMPDIR"}) {
        if (const char* base = std::getenv(env_key); base != nullptr && *base != '\0') {
            return core::PathToUtf8(core::PathFromUtf8(base) / name);
        }
    }
    return core::PathToUtf8(std::filesystem::path(".") / name);
}

namespace os {

core::Str ExecutableDir() {
    return {};
}

} // namespace os
} // namespace platform
