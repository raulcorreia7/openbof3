#pragma once

// Authentic dev console and universal studio sandbox command parser executed
// against the running bof3-decomp engine: help, status, warp, scene,
// enter_battle, boss <0..34>, spell_sandbox [caster] <spell> [enc],
// give_item, set_hp, reload_mods, vanilla <on|off>, ab_toggle, diag,
// occlusion, wind, lang. Delegates all area/battle/spell transitions to
// SceneTransitionController.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include "games/bof3/bridge/scene/scene_classifier.hpp"
#include "games/bof3/bridge/scene/scene_transition.hpp"

namespace bof3::bridge {

using ::core::StrView;
using ::core::usize;

struct DevCommandHostCallbacks {
    void* user_data = nullptr;
    bool (*reload_mods)(void* user_data) = nullptr;
    void (*set_vanilla)(void* user_data, bool vanilla) = nullptr;
    bool (*set_lang)(void* user_data, StrView bcp47) = nullptr;
    void (*set_visual_diag)(void* user_data, const VisualDiagnosticsConfig& cfg) = nullptr;
};

struct DevReplySink {
    char* buf = nullptr;
    usize capacity = 0u;
    usize* out_size = nullptr;

    [[nodiscard]] bool Write(StrView text) const noexcept;
};

class DevBridge {
public:
    void SetCallbacks(const DevCommandHostCallbacks& callbacks) noexcept { m_callbacks = callbacks; }
    void TickPending() { m_transitions.Tick(); }
    void ClearPending() noexcept { m_transitions.Clear(); }
    void SetEnhancementPolicy(const EnhancementPolicy& policy) noexcept {
        m_diag.vanilla = policy.IsVanilla();
        m_transitions.SetEnhancementPolicy(policy);
    }
    void SyncVanillaFlag(bool vanilla) noexcept { SetEnhancementPolicy(EnhancementPolicyForMode(vanilla)); }
    [[nodiscard]] const VisualDiagnosticsConfig& Diagnostics() const noexcept { return m_diag; }

    [[nodiscard]] bool Execute(StrView command_line, char* out_reply, usize capacity, usize* out_size);

private:
    void NotifyVisualDiag() noexcept;
    [[nodiscard]] ::core::Opt<bool> HandleSceneCommands(StrView verb, StrView rest, const DevReplySink& reply);
    [[nodiscard]] ::core::Opt<bool> HandleBattleAndBossCommands(StrView verb, StrView rest, const DevReplySink& reply);
    [[nodiscard]] ::core::Opt<bool> HandlePartyAndSaveCommands(StrView verb, StrView rest, const DevReplySink& reply);
    [[nodiscard]] ::core::Opt<bool> HandleModAndInspectCommands(StrView verb, StrView rest, const DevReplySink& reply);
    [[nodiscard]] ::core::Opt<bool> HandleReplayAndSnapshotCommands(StrView verb, StrView rest,
                                                                    const DevReplySink& reply);

    DevCommandHostCallbacks m_callbacks{};
    SceneTransitionController m_transitions{};
    VisualDiagnosticsConfig m_diag{};
};

} // namespace bof3::bridge
