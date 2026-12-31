#pragma once

#include <engine/core/scalars.hpp>

#include <cstdint>
#include <span>

namespace psx {
struct StubHit {
    const char* name;
    u64 calls;
};

void Stub(const char* name);
void ReportStubs();
void ResetStubs() noexcept;
void SetPalVideoMode(bool pal);

std::span<const StubHit> StubHits();

} // namespace psx
