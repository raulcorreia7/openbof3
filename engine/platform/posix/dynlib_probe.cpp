#include <engine/platform/dynlib.hpp>

namespace platform::os {

ModulePlatform HostModulePlatform() noexcept {
    return ModulePlatform::Linux;
}

bool DynLib::IsModuleMapped(core::StrView /*path_substring*/) noexcept {
    return false;
}

} // namespace platform::os
