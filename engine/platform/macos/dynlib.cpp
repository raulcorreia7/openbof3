#include <engine/platform/dynlib.hpp>

#include <mach-o/dyld.h>

namespace platform::os {

ModulePlatform HostModulePlatform() noexcept {
    return ModulePlatform::MacOS;
}

bool DynLib::IsModuleMapped(core::StrView path_substring) noexcept {
    if (path_substring.empty()) return false;
    const core::u32 count = ::_dyld_image_count();
    for (core::u32 i = 0u; i < count; ++i) {
        const char* name = ::_dyld_get_image_name(i);
        if (name != nullptr && core::StrView{name}.contains(path_substring)) {
            return true;
        }
    }
    return false;
}

} // namespace platform::os
