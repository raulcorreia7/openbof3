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

    void open(const core::Str& core_path, const core::Str& source, const core::Str& profile);
    void tick(sim::HostBridge& bridge);
    [[nodiscard]] f64 fps() const;
    [[nodiscard]] u64 rendered_frames() const;
    [[nodiscard]] u64 audible_frames() const;
    [[nodiscard]] u64 xrun_count() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace client
