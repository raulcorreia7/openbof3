#pragma once

#include <engine/base/scalars.hpp>

namespace fixtures {

class AllocationCounter {
public:
    AllocationCounter() noexcept;
    AllocationCounter(const AllocationCounter&) = delete;
    AllocationCounter& operator=(const AllocationCounter&) = delete;

    [[nodiscard]] core::u64 finish() const noexcept;

private:
    core::u64 baseline_;
};

} // namespace fixtures
