#pragma once

#include <foundation/base/scalars.hpp>

namespace fixtures {

class AllocationCounter {
public:
    AllocationCounter() noexcept;
    AllocationCounter(const AllocationCounter&) = delete;
    AllocationCounter& operator=(const AllocationCounter&) = delete;

    [[nodiscard]] foundation::scalars::u64 finish() const noexcept;

private:
    foundation::scalars::u64 baseline_;
};

} // namespace fixtures
