#pragma once

// Scriptable DevBridge built on sim::DevCommandRegistry: preserves 100% of
// legacy plain-text commands (help, status, warp, scene, enter_battle, boss,
// spell_sandbox, give_item, set_hp, reload_mods, vanilla, ab_toggle, diag,
// occlusion, wind, lang) while adding structured `--json` envelopes, runtime
// command/panel registration, Luau bindings, and structured camera/lighting/
// csm/ecs/party/flag/metrics/snapshot/spell_catalog/spell_preview commands.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/dev_command_registry.hpp>

#include "games/bof3/bridge/host/dev_spell_catalog.hpp"
#include "games/bof3/bridge/scene/scene_classifier.hpp"
#include "games/bof3/bridge/scene/scene_transition.hpp"

#include <algorithm>
#include <format>
#include <limits>
#include <utility>

namespace sim {
class LuauHost;
} // namespace sim

namespace bof3::bridge {

using ::core::f32;
using ::core::i32;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::u64;
using ::core::usize;

struct DevCameraSnapshot {
    f32 cam_x = 0.0f;
    f32 cam_y = 0.0f;
    f32 cam_yaw = 0.0f;
    i32 camera_offset_y = 0;
    u32 area_id = 0u;
    ::core::i8 stage_anchor = 0;
    u32 stage_top = 0u;
    u32 combatant_count = 0u;
};

struct DevMetricsSnapshot {
    u64 frame_counter = 0u;
    u64 tick_count = 0u;
    u64 reload_count = 0u;
    usize primitive_count = 0u;
    u64 tex_cache_hits = 0u;
    u64 tex_cache_uploads = 0u;
    usize tex_cache_size = 0u;
    u64 state_crc = 0u;
};

struct DevCommandHostCallbacks {
    void* user_data = nullptr;
    bool (*reload_mods)(void* user_data) = nullptr;
    void (*set_vanilla)(void* user_data, bool vanilla) = nullptr;
    bool (*set_lang)(void* user_data, StrView bcp47) = nullptr;
    void (*set_visual_diag)(void* user_data, const VisualDiagnosticsConfig& cfg) = nullptr;
    bool (*query_camera)(void* user_data, DevCameraSnapshot& out) = nullptr;
    bool (*query_metrics)(void* user_data, DevMetricsSnapshot& out) = nullptr;
    bool (*read_vfs_text)(void* user_data, StrView path, Str& out_text) = nullptr;
};

struct DevReplySink {
    char* buf = nullptr;
    usize capacity = 0u;
    usize* out_size = nullptr;

    [[nodiscard]] bool Write(StrView text) const noexcept;

    template <class... Args> [[nodiscard]] bool Format(std::format_string<Args...> fmt, Args&&... args) const {
        if (!buf || capacity == 0u) {
            if (out_size) *out_size = std::formatted_size(fmt, std::forward<Args>(args)...);
            return false;
        }
        // The ABI counts payload bytes and requires a terminator even on a short write.
        const auto limit = std::min<usize>(capacity - 1u, std::numeric_limits<::core::isize>::max());
        const auto result = std::format_to_n(buf, static_cast<::core::isize>(limit), fmt, std::forward<Args>(args)...);
        *result.out = '\0';
        const auto bytes = static_cast<usize>(result.size);
        if (out_size) *out_size = bytes;
        return bytes <= limit;
    }
};

class DevBridge {
public:
    DevBridge();

    void SetCallbacks(const DevCommandHostCallbacks& callbacks) noexcept;
    void TickPending() { m_transitions.Tick(); }
    void ClearPending() noexcept { m_transitions.Clear(); }
    void SetPreviewReframing(bool enabled) noexcept { m_transitions.SetPreviewReframing(enabled); }
    void SetEnhancementPolicy(const EnhancementPolicy& policy) noexcept {
        m_diag.vanilla = policy.IsVanilla();
        m_transitions.SetEnhancementPolicy(policy);
    }
    void SyncVanillaFlag(bool vanilla) noexcept { SetEnhancementPolicy(EnhancementPolicyForMode(vanilla)); }
    [[nodiscard]] const VisualDiagnosticsConfig& Diagnostics() const noexcept { return m_diag; }
    [[nodiscard]] sim::DevCommandRegistry& Registry() noexcept { return m_registry; }
    [[nodiscard]] const sim::DevCommandRegistry& Registry() const noexcept { return m_registry; }
    [[nodiscard]] DevSpellCatalog& SpellCatalog() noexcept { return m_spell_catalog; }
    [[nodiscard]] const DevSpellCatalog& SpellCatalog() const noexcept { return m_spell_catalog; }

    [[nodiscard]] bool Execute(StrView command_line, char* out_reply, usize capacity, usize* out_size);

private:
    void RegisterCoreCommands();
    void RegisterSceneAndGameplayCommands();
    void RegisterInspectionCommands();
    void RegisterSpellCommands();
    void RegisterDefaultPanels();
    void NotifyVisualDiag() noexcept;

    [[nodiscard]] sim::DevCommandResult CmdWarpOrScene(const sim::DevCommandContext& ctx);
    [[nodiscard]] sim::DevCommandResult CmdEnterBattle(const sim::DevCommandContext& ctx);
    [[nodiscard]] sim::DevCommandResult CmdBoss(const sim::DevCommandContext& ctx);
    [[nodiscard]] sim::DevCommandResult CmdSpellSandbox(const sim::DevCommandContext& ctx);
    [[nodiscard]] static sim::DevCommandResult CmdGiveItem(StrView rest);
    [[nodiscard]] static sim::DevCommandResult CmdSetHp(StrView rest);
    [[nodiscard]] static sim::DevCommandResult CmdParty(StrView rest);
    [[nodiscard]] static sim::DevCommandResult CmdFlag(const sim::DevCommandContext& ctx);
    [[nodiscard]] sim::DevCommandResult CmdCamera(StrView rest) const;
    [[nodiscard]] sim::DevCommandResult CmdLighting(StrView rest);
    [[nodiscard]] sim::DevCommandResult CmdCsm(StrView rest);
    [[nodiscard]] sim::DevCommandResult CmdEcs() const;
    [[nodiscard]] sim::DevCommandResult CmdMetrics() const;
    [[nodiscard]] sim::DevCommandResult CmdSnapshot() const;
    [[nodiscard]] sim::DevCommandResult CmdSpellCatalog(StrView rest);
    [[nodiscard]] sim::DevCommandResult CmdSpellPreview(StrView rest);

    sim::DevCommandRegistry m_registry{};
    DevCommandHostCallbacks m_callbacks{};
    SceneTransitionController m_transitions{};
    VisualDiagnosticsConfig m_diag{};
    DevSpellCatalog m_spell_catalog{};
};

// Exposes `bof3_dev` table (exec, register_command, register_panel, panels) to Luau mods.
void RegisterDevBridgeLuauApi(sim::LuauHost& luau, DevBridge& dev_bridge);

} // namespace bof3::bridge
