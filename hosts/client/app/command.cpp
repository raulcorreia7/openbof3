#include "command.hpp"

#include <engine/client/editor/platform.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/replay.hpp>

#include <algorithm>
#include <ranges>
#include <stdexcept>

namespace client {

using core::StrView;

namespace {

constexpr std::pair<StrView, u32> kHostBindings[] = {
    {"reload", InputKeyReload},
    {"module", InputKeyReloadGame},
    {"mods", InputKeyMods},
    {"dev_overlay", InputKeyDevOverlay},
    {"dev_console", InputKeyDevConsole},
    {"rewind", InputKeyRewind},
    {"pause", InputKeyPause},
    {"step", InputKeyFrameStep},
    {"fast", InputKeyFastForward},
    {"screenshot", InputKeyScreenshot},
};

void TrimLeadingSpaces(StrView& text) noexcept {
    while (!text.empty() && core::IsAsciiSpace(text.front())) text.remove_prefix(1u);
}

StrView NextToken(StrView& rest) noexcept {
    TrimLeadingSpaces(rest);
    usize end = 0u;
    while (end < rest.size() && !core::IsAsciiSpace(rest[end])) ++end;
    const StrView tok = rest.substr(0u, end);
    rest.remove_prefix(end);
    return tok;
}

u32 ButtonMask(StrView name) {
    for (const auto& [binding, mask] : kHostBindings)
        if (binding == name) return mask;
    if (const auto game = sim::ParseReplayButtonToken(name)) return *game;
    throw std::invalid_argument("unknown input " + Str{name});
}

void BindPhysicalKey(Command& cmd, StrView name, const InputActionMap* bindings) {
    const auto code = InputActionMap::ScancodeFromName(name);
    cmd.shortcut = ShortcutForKey(code);
    if (bindings) cmd.input.held_mask = bindings->ActionMaskForKey(code);
    if (cmd.shortcut == Shortcut::None && !cmd.input.held_mask) throw std::invalid_argument("unbound key");
}

void BindCommand(Command& cmd, StrView key, StrView& rest, const InputActionMap* bindings) {
    if (key == "share") {
        cmd.shortcut = Shortcut::Report;
    } else if (key == "key") {
        BindPhysicalKey(cmd, NextToken(rest), bindings);
    } else {
        for (const auto part : key | std::views::split('+')) {
            if (part.empty() && part.begin() == key.end()) break;
            cmd.input.held_mask |= ButtonMask(StrView{part.begin(), part.end()});
        }
    }
}

} // namespace

Command ParseCommand(const Str& line, const InputActionMap* bindings) {
    Command cmd;
    StrView rest = line;
    const StrView key = NextToken(rest);
    if (key.empty()) throw std::invalid_argument("expected KEY FRAMES [PNG]");
    TrimLeadingSpaces(rest);
    if (key == "dev") {
        cmd.dev_command = rest.empty() ? Str{"help"} : Str{rest};
        cmd.frames = 0u;
        return cmd;
    }
    if (key == "editor") {
        cmd.editor_command = rest.empty() ? Str{"toggle"} : Str{rest};
        cmd.frames = 0u;
        return cmd;
    }
    if (key == "shot") {
        if (rest.empty()) throw std::invalid_argument("expected shot PNG");
        cmd.capture.assign(rest);
        cmd.frames = 1u;
        return cmd;
    }
    BindCommand(cmd, key, rest, bindings);
    constexpr u32 kMaxScriptCommandFrames = 36000u;
    const auto frames = core::ParseIntegerExact<u32>(NextToken(rest));
    if (!frames || *frames == 0u || *frames > kMaxScriptCommandFrames)
        throw std::invalid_argument("expected KEY FRAMES [PNG]");
    cmd.frames = *frames;
    TrimLeadingSpaces(rest);
    cmd.capture.assign(rest);
    cmd.input.pressed_mask = cmd.input.held_mask;
    return cmd;
}

} // namespace client
