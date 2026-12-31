#include "games/bof3/bridge/host/dev_bridge.hpp"

#include "dev_bridge_internal.hpp"
#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/state/native_runtime.hpp"

#include <algorithm>
#include <array>
#include <format>

namespace bof3::bridge {
namespace {

using ::core::f32;
using ::core::u8;

[[nodiscard]] ::core::Opt<u8> ParseOcclusionMode(StrView tok) noexcept {
    if (const auto n = dev_parse::ParseU32(tok); n.has_value() && *n <= 7u) return static_cast<u8>(*n);
    struct Entry {
        StrView name;
        u8 mode;
    };
    static constexpr std::array<Entry, 15> kModes{{
        {"off", 0u},
        {"backlit", 1u},
        {"rim", 1u},
        {"backlit_rim", 1u},
        {"dither", 2u},
        {"stipple", 2u},
        {"dithered_stipple", 2u},
        {"cutaway", 3u},
        {"soft_cutaway", 3u},
        {"glass", 4u},
        {"fresnel", 4u},
        {"fresnel_glass", 4u},
        {"crystal", 5u},
        {"crystal_echo", 5u},
        {"contour", 7u},
    }};
    for (const auto& entry : kModes) {
        if (tok == entry.name) return entry.mode;
    }
    if (tok == "ink" || tok == "silhouette" || tok == "ink_silhouette") return u8{6u};
    return {};
}

[[nodiscard]] ::core::Opt<WindMode> ParseWindMode(StrView tok) noexcept {
    if (tok == "off" || tok == "0") return WindMode::Off;
    if (tok == "on" || tok == "1") return WindMode::On;
    if (tok == "reduced" || tok == "low" || tok == "2") return WindMode::Reduced;
    return {};
}

[[nodiscard]] StrView WindModeName(WindMode mode) noexcept {
    switch (mode) {
    case WindMode::Off:
        return "off";
    case WindMode::On:
        return "on";
    case WindMode::Reduced:
        return "reduced";
    }
    return "on";
}

[[nodiscard]] bool ApplyDiagFlag(VisualDiagnosticsConfig& diag, StrView key, bool flag) noexcept {
    struct Entry {
        StrView name;
        bool VisualDiagnosticsConfig::* field;
    };
    static constexpr std::array<Entry, 9> kFlags{{
        {"shadows", &VisualDiagnosticsConfig::shadows_enabled},
        {"ao", &VisualDiagnosticsConfig::ao_enabled},
        {"reflections", &VisualDiagnosticsConfig::reflections_enabled},
        {"lighting", &VisualDiagnosticsConfig::lighting_enabled},
        {"extensions", &VisualDiagnosticsConfig::sprite_extensions_enabled},
        {"normals", &VisualDiagnosticsConfig::debug_normals},
        {"depth", &VisualDiagnosticsConfig::debug_depth},
        {"debug_ao", &VisualDiagnosticsConfig::debug_ao},
        {"debug_shadow", &VisualDiagnosticsConfig::debug_shadow},
    }};
    for (const auto& entry : kFlags) {
        if (key == entry.name) {
            diag.*(entry.field) = flag;
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool HandleDiagCommand(VisualDiagnosticsConfig& diag, StrView rest, const DevReplySink& reply,
                                     bool& notify) {
    const StrView key = dev_parse::NextToken(rest);
    if (key.empty() || key == "status") {
        return reply.Write(std::format("ok: diag vanilla={} shadows={} ao={} reflections={} lighting={} "
                                       "extensions={} normals={} depth={} debug_ao={} debug_shadow={} occ={} "
                                       "wind={}",
                                       diag.vanilla ? 1 : 0, diag.shadows_enabled ? 1 : 0, diag.ao_enabled ? 1 : 0,
                                       diag.reflections_enabled ? 1 : 0, diag.lighting_enabled ? 1 : 0,
                                       diag.sprite_extensions_enabled ? 1 : 0, diag.debug_normals ? 1 : 0,
                                       diag.debug_depth ? 1 : 0, diag.debug_ao ? 1 : 0, diag.debug_shadow ? 1 : 0,
                                       diag.occlusion_mode, WindModeName(diag.wind_mode)));
    }
    if (key == "reset") {
        const bool keep_vanilla = diag.vanilla;
        diag = {};
        diag.vanilla = keep_vanilla;
        notify = true;
        return reply.Write("ok: diag reset");
    }
    bool flag = false;
    if (!dev_parse::ParseBool(dev_parse::NextToken(rest), flag)) {
        return reply.Write("err: usage diag <status|reset|shadows|ao|reflections|lighting|extensions|"
                           "normals|depth|debug_ao|debug_shadow> [on|off]");
    }
    if (!ApplyDiagFlag(diag, key, flag)) {
        return reply.Write(std::format("err: unknown diag key '{}'", key));
    }
    notify = true;
    return reply.Write(std::format("ok: diag {}={}", key, flag ? "on" : "off"));
}

} // namespace

bool DevReplySink::Write(StrView text) const noexcept {
    const usize len = text.size();
    if (out_size != nullptr) *out_size = len;
    if (buf == nullptr || capacity == 0u) return false;
    const usize limit = capacity - 1u;
    const usize written = len < limit ? len : limit;
    std::copy_n(text.data(), written, buf);
    buf[written] = '\0';
    return len <= limit;
}

void DevBridge::NotifyVisualDiag() noexcept {
    if (m_callbacks.set_visual_diag != nullptr) {
        m_callbacks.set_visual_diag(m_callbacks.user_data, m_diag);
    }
}

::core::Opt<bool> DevBridge::HandleModAndInspectCommands(StrView verb, StrView rest, const DevReplySink& reply) {
    if (verb == "help") {
        return reply.Write("commands: help status warp <area> [x z] scene <area> enter_battle <enc_id> "
                           "boss <0..34> spell_sandbox [caster] <spell> [enc] give_item <cat> <id> [qty] "
                           "set_hp <slot> <hp> reload_mods vanilla <on|off> ab_toggle "
                           "diag [status|reset|<flag> <on|off>] occlusion <0..7|name> [strength] [softness] "
                           "wind <on|off|reduced> lang <bcp47>");
    }
    if (verb == "status") {
        const WorldState w = ReadWorldState();
        return reply.Write(std::format("mode={} area={} frame={} scene={} step={} party={} enemies={} zenny={} "
                                       "vanilla={} occ={} occ_str={:.2f} occ_soft={:.2f} wind={}",
                                       w.game_mode, w.area_id, w.frame_count, w.scenario_id, w.scenario_step,
                                       w.party_count, w.enemy_count, w.zenny, HookSystem::IsVanillaMode() ? 1 : 0,
                                       m_diag.occlusion_mode, m_diag.occlusion_strength, m_diag.occlusion_softness,
                                       WindModeName(m_diag.wind_mode)));
    }
    if (verb == "reload_mods") {
        if (m_callbacks.reload_mods == nullptr) return reply.Write("err: reload_mods unavailable");
        const bool ok = m_callbacks.reload_mods(m_callbacks.user_data);
        return reply.Write(ok ? "ok: mods reloaded" : "err: mod reload failed");
    }
    if (verb == "lang") {
        const StrView tag = dev_parse::NextToken(rest);
        if (tag.empty() || m_callbacks.set_lang == nullptr) return reply.Write("err: usage lang <bcp47>");
        const bool ok = m_callbacks.set_lang(m_callbacks.user_data, tag);
        return reply.Write(ok ? std::format("ok: lang={}", tag) : "err: invalid locale");
    }
    return {};
}

::core::Opt<bool> DevBridge::HandleReplayAndSnapshotCommands(StrView verb, StrView rest, const DevReplySink& reply) {
    if (verb == "vanilla" || verb == "ab_toggle") {
        bool flag = !m_diag.vanilla;
        if (verb == "vanilla" && !dev_parse::ParseBool(dev_parse::NextToken(rest), flag)) {
            return reply.Write("err: usage vanilla <on|off>");
        }
        m_diag.vanilla = flag;
        if (m_callbacks.set_vanilla != nullptr) {
            m_callbacks.set_vanilla(m_callbacks.user_data, flag);
        } else {
            HookSystem::SetVanillaMode(flag);
        }
        NotifyVisualDiag();
        return reply.Write(verb == "ab_toggle" ? std::format("ok: ab_toggle mode={}", flag ? "vanilla" : "enhanced")
                                               : std::format("ok: vanilla={}", flag ? "on" : "off"));
    }
    if (verb == "occlusion") {
        const auto mode_opt = ParseOcclusionMode(dev_parse::NextToken(rest));
        if (!mode_opt) {
            return reply.Write("err: usage occlusion <0..7|off|rim|stipple|cutaway|glass|crystal|ink|contour> "
                               "[strength 0..1] [softness 0..1]");
        }
        m_diag.occlusion_mode = *mode_opt;
        if (const auto strength_opt = dev_parse::ParseF32(dev_parse::NextToken(rest)); strength_opt.has_value()) {
            m_diag.occlusion_strength = std::clamp<f32>(*strength_opt, 0.0f, 1.0f);
        }
        if (const auto soft_opt = dev_parse::ParseF32(dev_parse::NextToken(rest)); soft_opt.has_value()) {
            m_diag.occlusion_softness = std::clamp<f32>(*soft_opt, 0.0f, 1.0f);
        }
        NotifyVisualDiag();
        return reply.Write(std::format("ok: occlusion mode={} strength={:.2f} softness={:.2f}", m_diag.occlusion_mode,
                                       m_diag.occlusion_strength, m_diag.occlusion_softness));
    }
    if (verb == "wind") {
        const auto mode_opt = ParseWindMode(dev_parse::NextToken(rest));
        if (!mode_opt) return reply.Write("err: usage wind <on|off|reduced>");
        m_diag.wind_mode = *mode_opt;
        NotifyVisualDiag();
        return reply.Write(std::format("ok: wind={}", WindModeName(m_diag.wind_mode)));
    }
    if (verb == "diag") {
        bool notify = false;
        const bool ok = HandleDiagCommand(m_diag, rest, reply, notify);
        if (notify) NotifyVisualDiag();
        return ok;
    }
    return {};
}

bool DevBridge::Execute(StrView command_line, char* out_reply, usize capacity, usize* out_size) {
    const DevReplySink reply{.buf = out_reply, .capacity = capacity, .out_size = out_size};
    StrView rest = command_line;
    const StrView verb = dev_parse::NextToken(rest);
    if (verb.empty()) return reply.Write("err: empty command");

    if (const auto r = HandleModAndInspectCommands(verb, rest, reply); r.has_value()) return *r;
    if (const auto r = HandleSceneCommands(verb, rest, reply); r.has_value()) return *r;
    if (const auto r = HandleBattleAndBossCommands(verb, rest, reply); r.has_value()) return *r;
    if (const auto r = HandlePartyAndSaveCommands(verb, rest, reply); r.has_value()) return *r;
    if (const auto r = HandleReplayAndSnapshotCommands(verb, rest, reply); r.has_value()) return *r;
    return reply.Write(std::format("err: unknown command '{}'", verb));
}

} // namespace bof3::bridge
