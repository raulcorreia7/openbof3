#pragma once

// Authentic dev console commands executed directly against the running bof3-decomp engine:
// warp <area> [x z], enter_battle <enc_id>, spell_sandbox <spell> [enc], give_item,
// set_hp, reload_mods, vanilla <on|off>, status, help.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <functional>

namespace bof3::bridge {

using ::core::i32;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::usize;

struct DevCommandHostCallbacks {
    void* user_data = nullptr;
    bool (*reload_mods)(void* user_data) = nullptr;
    void (*set_vanilla)(void* user_data, bool vanilla) = nullptr;
    bool (*set_lang)(void* user_data, StrView bcp47) = nullptr;
};

struct PendingDevAction {
    enum class Kind : ::core::u8 {
        None = 0,
        Warp,
        EnterBattle,
        SpellSandbox,
    };

    Kind kind = Kind::None;
    u32 area_id = 0u;
    i32 pos_x = -1;
    i32 pos_z = -1;
    u32 encounter_id = 0u;
    u32 spell_id = 0u;
    i32 ticks_remaining = 0;
};

class DevBridge {
public:
    void SetCallbacks(const DevCommandHostCallbacks& callbacks) noexcept { m_callbacks = callbacks; }
    void TickPending();
    void ClearPending() noexcept { m_pending = {}; }

    [[nodiscard]] bool Execute(StrView command_line, char* out_reply, usize capacity, usize* out_size);

private:
    DevCommandHostCallbacks m_callbacks{};
    PendingDevAction m_pending{};
};

} // namespace bof3::bridge
