#include <engine/core/constants.hpp>
#include <engine/platform/os.hpp>

namespace platform::os {

core::u32 QueryHostCacheLineBytes() noexcept {
    return static_cast<core::u32>(core::kDestructiveInterferenceBytes);
}

core::u64 QueryHostRamMb() noexcept {
    return 0u;
}

} // namespace platform::os
