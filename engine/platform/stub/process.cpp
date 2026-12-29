#include <engine/platform/process.hpp>

namespace platform::os::internal {

core::Expected<int, core::Str> SpawnAndWaitOs(const std::vector<core::Str>&) {
    return std::unexpected(core::Str{"process: spawning is unsupported on this platform"});
}

} // namespace platform::os::internal
