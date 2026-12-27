#include <engine/core/scalars.hpp>

namespace core::detail {

namespace {
constexpr u32 kDefaultCacheLineBytes = 64u;
} // namespace

u32 QueryHostCacheLineBytes() noexcept {
    return kDefaultCacheLineBytes;
}

u64 QueryHostRamMb() noexcept {
    return 0u;
}

void CoarseSleepPlatformNs(i64 /*coarse_ns*/) noexcept {}

} // namespace core::detail
