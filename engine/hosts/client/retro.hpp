#pragma once

#include <engine/sim/host_bridge.hpp>

namespace client {

using namespace core;

// One explicitly selected software core per frontend thread.
class Retro {
public:
    Retro();
    ~Retro();
    Retro(const Retro&) = delete;
    Retro& operator=(const Retro&) = delete;

    void Open(const core::Str& core_path, const core::Str& source, const core::Str& profile);
    void Tick(sim::HostBridge& bridge);
    [[nodiscard]] f64 Fps() const;
    [[nodiscard]] u64 RenderedFrames() const;
    [[nodiscard]] u64 AudibleFrames() const;
    [[nodiscard]] u64 XrunCount() const;

private:
    struct State;
    std::unique_ptr<State> m_state;
};

} // namespace client
