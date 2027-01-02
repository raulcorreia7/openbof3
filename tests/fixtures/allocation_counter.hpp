#pragma once

#include <engine/core/scalars.hpp>

namespace fixtures {

class AllocationCounter {
public:
    AllocationCounter() noexcept;
    AllocationCounter(const AllocationCounter&) = delete;
    AllocationCounter& operator=(const AllocationCounter&) = delete;

    [[nodiscard]] core::u64 Finish() const noexcept;
    [[nodiscard]] static bool VerifyHooked() noexcept;

private:
    core::u64 m_baseline_new;
    core::u64 m_baseline_heap;
};

} // namespace fixtures
