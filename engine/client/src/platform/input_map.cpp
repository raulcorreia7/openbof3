#include <engine/client/platform.hpp>

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <toml++/toml.hpp>

#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL.h>
#endif

namespace engine::client {

namespace {

constexpr std::pair<u32, StrView> kActionNames[] = {
    {InputKeyUp, "up"},
    {InputKeyDown, "down"},
    {InputKeyLeft, "left"},
    {InputKeyRight, "right"},
    {InputKeyConfirm, "confirm"},
    {InputKeyCancel, "cancel"},
    {InputKeyMenu, "menu"},
    {InputKeySelect, "select"},
    {InputKeyLeftStick, "left_stick"},
    {InputKeyRightStick, "right_stick"},
    {InputKeyAction, "action"},
    {InputKeyLeader, "leader"},
    {InputKeyPrevious, "rotate_left"},
    {InputKeyNext, "rotate_right"},
    {InputKeyAuxNorth, "aux_north"},
    {InputKeyAuxWest, "aux_west"},
    {InputKeySave, "quick_save"},
    {InputKeyLoad, "quick_load"},
    {InputKeyRewind, "rewind"},
    {InputKeyReload, "reload_mods"},
    {InputKeyReloadGame, "reload_module"},
    {InputKeyShare, "diagnostic"},
    {InputKeyEscape, "escape"},
    {InputKeyPause, "pause"},
    {InputKeyFrameStep, "frame_step"},
    {InputKeyFastForward, "fast_forward"},
    {InputKeyScreenshot, "screenshot"},
    {InputKeyMods, "mods"},
    {InputKeyDevOverlay, "dev_overlay"},
    {InputKeyDevConsole, "dev_console"},
};

constexpr std::pair<u32, u32> kDefaultKeyBindings[] = {
    // USB HID / SDL3 scancode constants (identical even when ENGINE_HAS_SDL3 is off).
    {82u, InputKeyUp},      {26u, InputKeyUp},         {81u, InputKeyDown},         {22u, InputKeyDown},
    {80u, InputKeyLeft},    {4u, InputKeyLeft},        {79u, InputKeyRight},        {7u, InputKeyRight},
    {40u, InputKeyConfirm}, {44u, InputKeyConfirm},    {29u, InputKeyConfirm},      {42u, InputKeyCancel},
    {27u, InputKeyCancel},  {43u, InputKeyMenu},       {16u, InputKeyMenu},         {41u, InputKeyEscape},
    {11u, InputKeyAuxWest}, {5u, InputKeyAuxNorth},    {62u, InputKeySave},         {66u, InputKeyLoad},
    {21u, InputKeyRewind},  {63u, InputKeyReload},     {8u, InputKeyNext},          {20u, InputKeyPrevious},
    {9u, InputKeyAction},   {15u, InputKeyLeader},     {64u, InputKeyReloadGame},   {65u, InputKeyShare},
    {19u, InputKeyPause},   {55u, InputKeyFrameStep},  {225u, InputKeyFastForward}, {69u, InputKeyScreenshot},
    {67u, InputKeyMods},    {68u, InputKeyDevOverlay}, {53u, InputKeyDevConsole},
};

#if defined(ENGINE_HAS_SDL3)
constexpr std::pair<SDL_GamepadButton, InputKeyBits> kDefaultGamepadButtons[] = {
    {SDL_GAMEPAD_BUTTON_DPAD_UP, InputKeyUp},
    {SDL_GAMEPAD_BUTTON_DPAD_DOWN, InputKeyDown},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, InputKeyLeft},
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, InputKeyRight},
    {SDL_GAMEPAD_BUTTON_SOUTH, InputKeyConfirm},
    {SDL_GAMEPAD_BUTTON_EAST, InputKeyCancel},
    {SDL_GAMEPAD_BUTTON_WEST, InputKeyAuxWest},
    {SDL_GAMEPAD_BUTTON_NORTH, InputKeyAuxNorth},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, InputKeyLeftStick},
    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, InputKeyRightStick},
    {SDL_GAMEPAD_BUTTON_START, InputKeyMenu},
    {SDL_GAMEPAD_BUTTON_BACK, InputKeySelect},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, InputKeyPrevious},
    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, InputKeyNext},
};
#endif

} // namespace

void InputActionMap::reset_defaults() {
    key_bindings_.assign(std::begin(kDefaultKeyBindings), std::end(kDefaultKeyBindings));
    gamepad_bindings_.clear();
#if defined(ENGINE_HAS_SDL3)
    for (const auto& [button, bit] : kDefaultGamepadButtons) {
        gamepad_bindings_.emplace_back(static_cast<u32>(button), static_cast<u32>(bit));
    }
#endif
}

void InputActionMap::rebind_primary_key(u32 action_bit, u32 scancode) {
    if (action_bit == 0u || scancode == 0u) return;
    // Remove colliding binding for this scancode on other actions so one key maps cleanly.
    std::erase_if(key_bindings_, [&](const auto& pair) { return pair.first == scancode || pair.second == action_bit; });
    key_bindings_.emplace_back(scancode, action_bit);
}

void InputActionMap::clear_key_bindings(u32 action_bit) {
    std::erase_if(key_bindings_, [&](const auto& pair) { return pair.second == action_bit; });
}

void InputActionMap::add_key_binding(u32 scancode, u32 action_bit) {
    if (scancode == 0u || action_bit == 0u) return;
    for (const auto& pair : key_bindings_) {
        if (pair.first == scancode && pair.second == action_bit) return;
    }
    key_bindings_.emplace_back(scancode, action_bit);
}

u32 InputActionMap::action_mask_for_key(u32 scancode) const noexcept {
    u32 mask = InputKeyNone;
    for (const auto& [sc, bit] : key_bindings_) {
        if (sc == scancode) mask |= bit;
    }
    return mask;
}

u32 InputActionMap::action_mask_for_gamepad_button(u32 button) const noexcept {
    u32 mask = InputKeyNone;
    for (const auto& [btn, bit] : gamepad_bindings_) {
        if (btn == button) mask |= bit;
    }
    return mask;
}

StrView InputActionMap::action_name(u32 action_bit) noexcept {
    for (const auto& [bit, name] : kActionNames) {
        if (bit == action_bit) return name;
    }
    return {};
}

u32 InputActionMap::action_bit_from_name(StrView name) noexcept {
    for (const auto& [bit, label] : kActionNames) {
        if (label == name) return bit;
    }
    return 0u;
}

Str InputActionMap::scancode_name(u32 scancode) {
#if defined(ENGINE_HAS_SDL3)
    if (const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode)); name && *name) {
        return Str{name};
    }
#endif
    return "Key#" + std::to_string(scancode);
}

u32 InputActionMap::scancode_from_name(StrView name) {
    if (name.empty()) return 0u;
    if (name.starts_with("Key#")) {
        u32 value = 0u;
        for (char c : name.substr(4u)) {
            if (!std::isdigit(static_cast<unsigned char>(c))) return 0u;
            value = value * 10u + static_cast<u32>(c - '0');
        }
        return value;
    }
#if defined(ENGINE_HAS_SDL3)
    const Str owned{name};
    const SDL_Scancode sc = SDL_GetScancodeFromName(owned.c_str());
    if (sc != SDL_SCANCODE_UNKNOWN) return static_cast<u32>(sc);
#endif
    return 0u;
}

Str InputActionMap::format_action_keys(u32 action_bit) const {
    Str out;
    for (const auto& [sc, bit] : key_bindings_) {
        if (bit != action_bit) continue;
        if (!out.empty()) out += ", ";
        out += scancode_name(sc);
    }
    return out.empty() ? Str{"Unbound"} : out;
}

std::vector<std::pair<u32, Str>> InputActionMap::summary_labels() const {
    std::vector<std::pair<u32, Str>> out;
    out.reserve(std::size(kActionNames));
    for (const auto& [bit, name] : kActionNames) {
        (void)name;
        if (bit == InputKeyEscape || bit == InputKeyReloadGame || bit == InputKeyShare || bit == InputKeyPause ||
            bit == InputKeyFrameStep || bit == InputKeyFastForward || bit == InputKeyScreenshot ||
            bit == InputKeyMods || bit == InputKeyDevOverlay || bit == InputKeyDevConsole) {
            continue;
        }
        out.emplace_back(bit, format_action_keys(bit));
    }
    return out;
}

Str InputActionMap::serialize_toml() const {
    std::ostringstream out;
    out << "[keyboard]\n";
    for (const auto& [bit, name] : kActionNames) {
        out << name << " = [";
        bool first = true;
        for (const auto& [sc, b] : key_bindings_) {
            if (b != bit) continue;
            if (!first) out << ", ";
            first = false;
            out << std::quoted(scancode_name(sc));
        }
        out << "]\n";
    }
    return out.str();
}

bool InputActionMap::load_toml(StrView content) {
    try {
        const auto document = toml::parse(content);
        const auto* keyboard = document["keyboard"].as_table();
        if (!keyboard) return false;
        auto updated = *this;
        bool changed = false;
        for (const auto& [key, value] : *keyboard) {
            const u32 bit = action_bit_from_name(key.str());
            if (!bit) continue;
            const auto* codes = value.as_array();
            if (!codes) return false;
            updated.clear_key_bindings(bit);
            for (const auto& entry : *codes) {
                const auto name = entry.value<StrView>();
                if (!name) return false;
                const auto code = scancode_from_name(*name);
                if (!code) return false;
                updated.add_key_binding(code, bit);
            }
            changed = true;
        }
        if (changed) *this = std::move(updated);
        return changed;
    } catch (const toml::parse_error&) {
        return false;
    }
}

} // namespace engine::client
