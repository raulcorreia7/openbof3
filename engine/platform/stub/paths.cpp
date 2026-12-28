#include <engine/platform/paths.hpp>

namespace platform {

core::Str DefaultUserDataDir(core::StrView /*app_name*/) {
    return {};
}

} // namespace platform
