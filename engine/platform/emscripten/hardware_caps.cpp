#include <engine/platform/os.hpp>

namespace platform::os {

namespace {
constexpr core::u32 kDefaultCacheLineBytes = 64u;
} // namespace

core::u32 QueryHostCacheLineBytes() noexcept {
    return kDefaultCacheLineBytes;
}

core::u64 QueryHostRamMb() noexcept {
    return 0u;
}

} // namespace platform::os
