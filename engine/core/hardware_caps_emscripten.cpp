#include <engine/core/scalars.hpp>

namespace core::detail {

u32 QueryHostCacheLineBytes() noexcept {
    return 64u;
}

u64 QueryHostRamMb() noexcept {
    return 0u;
}

} // namespace core::detail
