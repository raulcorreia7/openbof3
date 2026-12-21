#pragma once

#include <bof3/session_controls.hpp>

#include "runtime/machine.h"
#include "scene_frame.hpp"

namespace bof3::transition {

[[nodiscard]] inline machine::VBlankStep run_frame(machine::Machine& machine, const machine::Pads& pads) {
    auto& console = *psx::ActiveConsole();
    auto& scene = *console.controls->story.scene;
    if (!begin_scene_frame(console.scene, scene)) return {};
    const auto step = machine.RunVBlank(pads);
    if (step.running && !end_scene_frame(scene, console.scene)) return {};
    return step;
}

} // namespace bof3::transition
