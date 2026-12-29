#include <engine/platform/os.hpp>
#include <engine/platform/paths.hpp>

namespace platform {

core::Str DefaultUserDataDir(core::StrView /*app_name*/) {
    return {};
}

namespace os {

core::Str ExecutableDir() {
    return {};
}

} // namespace os
} // namespace platform
