#include "command.hpp"

#include <engine/client/platform.hpp>

#include <algorithm>
#include <sstream>
#include <stdexcept>

namespace client {

using core::StrView;

Command ParseCommand(const Str& line) {
    static constexpr std::pair<StrView, u32> kEys[] = {{"none", 0},
                                                       {"up", InputKeyUp},
                                                       {"down", InputKeyDown},
                                                       {"left", InputKeyLeft},
                                                       {"right", InputKeyRight},
                                                       {"confirm", InputKeyConfirm},
                                                       {"cancel", InputKeyCancel},
                                                       {"menu", InputKeyMenu},
                                                       {"select", InputKeySelect},
                                                       {"l3", InputKeyLeftStick},
                                                       {"r3", InputKeyRightStick},
                                                       {"save", InputKeySave},
                                                       {"load", InputKeyLoad},
                                                       {"reload", InputKeyReload},
                                                       {"module", InputKeyReloadGame},
                                                       {"mods", InputKeyMods},
                                                       {"dev_overlay", InputKeyDevOverlay},
                                                       {"dev_console", InputKeyDevConsole},
                                                       {"rewind", InputKeyRewind},
                                                       {"aux_north", InputKeyAuxNorth},
                                                       {"action", InputKeyAction},
                                                       {"leader", InputKeyLeader},
                                                       {"aux_west", InputKeyAuxWest},
                                                       {"share", InputKeyShare},
                                                       {"pause", InputKeyPause},
                                                       {"step", InputKeyFrameStep},
                                                       {"fast", InputKeyFastForward},
                                                       {"screenshot", InputKeyScreenshot},
                                                       {"previous", InputKeyPrevious},
                                                       {"next", InputKeyNext}};
    Command cmd;
    Str key;
    std::istringstream input(line);
    if (!(input >> key)) {
        throw std::invalid_argument("expected KEY FRAMES [PNG]");
    }
    if (key == "dev") {
        std::getline(input >> std::ws, cmd.dev_command);
        if (cmd.dev_command.empty()) cmd.dev_command = "help";
        cmd.frames = 0u;
        return cmd;
    }
    if (key == "editor") {
        std::getline(input >> std::ws, cmd.editor_command);
        if (cmd.editor_command.empty()) cmd.editor_command = "toggle";
        cmd.frames = 0u;
        return cmd;
    }
    constexpr u32 kMaxScriptCommandFrames = 36000u;
    if (!(input >> cmd.frames) || !cmd.frames || cmd.frames > kMaxScriptCommandFrames) {
        throw std::invalid_argument("expected KEY FRAMES [PNG]");
    }
    std::getline(input >> std::ws, cmd.capture);
    std::istringstream chord{key};
    while (std::getline(chord, key, '+')) {
        const auto* const match = std::ranges::find_if(kEys, [&](const auto& binding) { return binding.first == key; });
        if (match == std::end(kEys)) throw std::invalid_argument("unknown input " + key);
        cmd.input.held_mask |= match->second;
    }
    cmd.input.pressed_mask = cmd.input.held_mask;
    return cmd;
}

} // namespace client
