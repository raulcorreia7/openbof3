#pragma once

#include <engine/core/scalars.hpp>

#include <cstdint>

namespace psx {

class IEventSink {
public:
    virtual ~IEventSink() = default;
    virtual void Raise(u32 desc, u32 spec) = 0;
};

} // namespace psx
