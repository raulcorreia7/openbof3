#include "command.hpp"

#include <engine/client/editor/platform.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/replay.hpp>

#include <algorithm>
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

u32 ParseChordMask(StrView chord) {
    u32 mask = 0u;
    while (!chord.empty()) {
        const usize plus = chord.find('+');
        const StrView part = plus == StrView::npos ? chord : chord.substr(0u, plus);
        const auto* const match =
            std::ranges::find_if(kHostBindings, [&](const auto& binding) { return binding.first == part; });
        if (match != std::end(kHostBindings))
            mask |= match->second;
        else if (const auto game = sim::ParseReplayButtonToken(part))
            mask |= *game;
        else
            throw std::invalid_argument("unknown input " + Str{part});
        if (plus == StrView::npos) break;
        chord.remove_prefix(plus + 1u);
    }
    return mask;
}

void BindPhysicalKey(Command& cmd, StrView name, const InputActionMap* bindings) {
    const auto code = InputActionMap::ScancodeFromName(name);
    cmd.shortcut = ShortcutForKey(code);
    if (bindings) cmd.input.held_mask = bindings->ActionMaskForKey(code);
    if (cmd.shortcut == Shortcut::None && !cmd.input.held_mask) throw std::invalid_argument("unbound key");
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
    if (key == "share")
        cmd.shortcut = Shortcut::Report;
    else if (key == "key")
        BindPhysicalKey(cmd, NextToken(rest), bindings);
    else
        cmd.input.held_mask = ParseChordMask(key);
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
