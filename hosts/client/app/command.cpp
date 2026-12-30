#include "command.hpp"

#include <engine/client/editor/platform.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <charconv>
#include <stdexcept>

namespace client {

using core::StrView;

namespace {

constexpr std::pair<StrView, u32> kKeyBindings[] = {{"none", 0},
                                                    {"up", InputKeyUp},
                                                    {"down", InputKeyDown},
                                                    {"left", InputKeyLeft},
                                                    {"right", InputKeyRight},
                                                    {"confirm", InputKeyConfirm},
                                                    {"cross", InputKeyConfirm},
                                                    {"cancel", InputKeyCancel},
                                                    {"circle", InputKeyCancel},
                                                    {"menu", InputKeyMenu},
                                                    {"triangle", InputKeyAuxNorth},
                                                    {"start", InputKeyMenu},
                                                    {"select", InputKeySelect},
                                                    {"l3", InputKeyLeftStick},
                                                    {"r3", InputKeyRightStick},
                                                    {"l1", InputKeyPrevious},
                                                    {"r1", InputKeyNext},
                                                    {"l2", InputKeyLeftTrigger},
                                                    {"r2", InputKeyRightTrigger},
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
                                                    {"square", InputKeyAction},
                                                    {"leader", InputKeyLeader},
                                                    {"aux_west", InputKeyAuxWest},
                                                    {"share", InputKeyShare},
                                                    {"pause", InputKeyPause},
                                                    {"step", InputKeyFrameStep},
                                                    {"fast", InputKeyFastForward},
                                                    {"screenshot", InputKeyScreenshot},
                                                    {"previous", InputKeyPrevious},
                                                    {"next", InputKeyNext}};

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
            std::ranges::find_if(kKeyBindings, [&](const auto& binding) { return binding.first == part; });
        if (match == std::end(kKeyBindings)) throw std::invalid_argument("unknown input " + Str{part});
        mask |= match->second;
        if (plus == StrView::npos) break;
        chord.remove_prefix(plus + 1u);
    }
    return mask;
}

} // namespace

Command ParseCommand(const Str& line) {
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
    constexpr u32 kMaxScriptCommandFrames = 36000u;
    const StrView frames_tok = NextToken(rest);
    u32 parsed_frames = 0u;
    const auto [ptr, ec] = std::from_chars(frames_tok.data(), frames_tok.data() + frames_tok.size(), parsed_frames);
    if (ec != std::errc{} || ptr != frames_tok.data() + frames_tok.size() || !parsed_frames ||
        parsed_frames > kMaxScriptCommandFrames) {
        throw std::invalid_argument("expected KEY FRAMES [PNG]");
    }
    cmd.frames = parsed_frames;
    TrimLeadingSpaces(rest);
    cmd.capture.assign(rest);
    cmd.input.held_mask = ParseChordMask(key);
    cmd.input.pressed_mask = cmd.input.held_mask;
    return cmd;
}

} // namespace client
