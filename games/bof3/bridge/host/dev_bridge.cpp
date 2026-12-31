#include "games/bof3/bridge/host/dev_bridge.hpp"

#include <engine/core/json/json.hpp>
#include <engine/sim/luau_host.hpp>

#include "dev_bridge_internal.hpp"
#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/state/native_runtime.hpp"

#include <algorithm>
#include <array>
#include <format>

namespace bof3::bridge {
namespace {

using ::core::u8;

[[nodiscard]] ::core::Opt<u8> ParseOcclusionMode(StrView tok) noexcept {
    if (const auto n = dev_parse::ParseU32(tok); n.has_value() && *n <= 7u) return static_cast<u8>(*n);
    struct Entry {
        StrView name;
        u8 mode;
    };
    static constexpr std::array<Entry, 18> kModes{{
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
        {"ink", 6u},
        {"silhouette", 6u},
        {"ink_silhouette", 6u},
        {"contour", 7u},
    }};
    for (const auto& entry : kModes) {
        if (tok == entry.name) return entry.mode;
    }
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

[[nodiscard]] Str FormatDiagJson(const VisualDiagnosticsConfig& diag) {
    const std::pair<StrView, bool> bool_fields[] = {
        {"vanilla", diag.vanilla},
        {"shadows", diag.shadows_enabled},
        {"ao", diag.ao_enabled},
        {"reflections", diag.reflections_enabled},
        {"lighting", diag.lighting_enabled},
        {"extensions", diag.sprite_extensions_enabled},
        {"normals", diag.debug_normals},
        {"depth", diag.debug_depth},
        {"debug_ao", diag.debug_ao},
        {"debug_shadow", diag.debug_shadow},
    };
    ::core::json::Writer w{256u};
    w.BeginObject();
    for (const auto& [k, v] : bool_fields) w.Key(k).value(v);
    w.Key("occlusion_mode").value(diag.occlusion_mode);
    w.Key("occlusion_strength").value(diag.occlusion_strength);
    w.Key("occlusion_softness").value(diag.occlusion_softness);
    w.Key("wind").value(WindModeName(diag.wind_mode));
    w.EndObject();
    return w.Take();
}

[[nodiscard]] sim::DevCommandResult HandleDiagCommand(VisualDiagnosticsConfig& diag, StrView rest, bool& notify) {
    const StrView key = dev_parse::NextToken(rest);
    if (key.empty() || key == "status") {
        Str msg = std::format("ok: diag vanilla={} shadows={} ao={} reflections={} lighting={} "
                              "extensions={} normals={} depth={} debug_ao={} debug_shadow={} occ={} wind={}",
                              diag.vanilla ? 1 : 0, diag.shadows_enabled ? 1 : 0, diag.ao_enabled ? 1 : 0,
                              diag.reflections_enabled ? 1 : 0, diag.lighting_enabled ? 1 : 0,
                              diag.sprite_extensions_enabled ? 1 : 0, diag.debug_normals ? 1 : 0,
                              diag.debug_depth ? 1 : 0, diag.debug_ao ? 1 : 0, diag.debug_shadow ? 1 : 0,
                              diag.occlusion_mode, WindModeName(diag.wind_mode));
        return sim::DevCommandResult::Ok(std::move(msg), FormatDiagJson(diag));
    }
    if (key == "reset") {
        const bool keep_vanilla = diag.vanilla;
        diag = {};
        diag.vanilla = keep_vanilla;
        notify = true;
        return sim::DevCommandResult::Ok("ok: diag reset", FormatDiagJson(diag));
    }
    bool flag = false;
    if (!dev_parse::ParseBool(dev_parse::NextToken(rest), flag)) {
        return sim::DevCommandResult::Err("usage diag <status|reset|shadows|ao|reflections|lighting|extensions|"
                                          "normals|depth|debug_ao|debug_shadow> [on|off]");
    }
    if (!ApplyDiagFlag(diag, key, flag)) {
        return sim::DevCommandResult::Err(std::format("unknown diag key '{}'", key));
    }
    notify = true;
    return sim::DevCommandResult::Ok(std::format("ok: diag {}={}", key, flag ? "on" : "off"), FormatDiagJson(diag));
}

[[nodiscard]] StrView ArgStr(std::span<const sim::LuauScalar> args, usize index) noexcept {
    if (index < args.size() && std::holds_alternative<Str>(args[index])) return std::get<Str>(args[index]);
    return {};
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

DevBridge::DevBridge() {
    RegisterCoreCommands();
    RegisterSceneAndGameplayCommands();
    RegisterInspectionCommands();
    RegisterSpellCommands();
    RegisterDefaultPanels();
}

void DevBridge::SetCallbacks(const DevCommandHostCallbacks& callbacks) noexcept {
    m_callbacks = callbacks;
    if (m_callbacks.read_vfs_text != nullptr) {
        Str json_text;
        if (m_callbacks.read_vfs_text(m_callbacks.user_data, "exports/encounter_table.json", json_text)) {
            (void)m_spell_catalog.LoadEncounterTableJson(json_text);
        }
    }
}

void DevBridge::NotifyVisualDiag() noexcept {
    if (m_callbacks.set_visual_diag != nullptr) {
        m_callbacks.set_visual_diag(m_callbacks.user_data, m_diag);
    }
}

void DevBridge::RegisterCoreCommands() {
    (void)m_registry.RegisterCommand(
        {.name = "status", .category = "inspect", .usage = "status", .summary = "show current game world status"},
        [this](const sim::DevCommandContext&) {
            const WorldState w = ReadWorldState();
            const bool van = HookSystem::IsVanillaMode();
            ::core::json::Writer jw{256u};
            jw.BeginObject()
                .Key("mode")
                .value(w.game_mode)
                .Key("area")
                .value(w.area_id)
                .Key("frame")
                .value(w.frame_count)
                .Key("scene")
                .value(w.scenario_id)
                .Key("step")
                .value(w.scenario_step)
                .Key("party")
                .value(w.party_count)
                .Key("enemies")
                .value(w.enemy_count)
                .Key("zenny")
                .value(w.zenny)
                .Key("vanilla")
                .value(van)
                .Key("occ")
                .value(m_diag.occlusion_mode)
                .Key("occ_str")
                .value(m_diag.occlusion_strength)
                .Key("occ_soft")
                .value(m_diag.occlusion_softness)
                .Key("wind")
                .value(WindModeName(m_diag.wind_mode))
                .EndObject();
            Str msg = std::format("mode={} area={} frame={} scene={} step={} party={} enemies={} zenny={} "
                                  "vanilla={} occ={} occ_str={:.2f} occ_soft={:.2f} wind={}",
                                  w.game_mode, w.area_id, w.frame_count, w.scenario_id, w.scenario_step, w.party_count,
                                  w.enemy_count, w.zenny, van ? 1 : 0, m_diag.occlusion_mode, m_diag.occlusion_strength,
                                  m_diag.occlusion_softness, WindModeName(m_diag.wind_mode));
            return sim::DevCommandResult::Ok(std::move(msg), jw.Take());
        });

    (void)m_registry.RegisterCommand({.name = "reload_mods",
                                      .category = "mods",
                                      .usage = "reload_mods",
                                      .summary = "reload mounted Luau mods",
                                      .mutates_state = true},
                                     [this](const sim::DevCommandContext&) {
                                         if (m_callbacks.reload_mods == nullptr)
                                             return sim::DevCommandResult::Err("reload_mods unavailable");
                                         const bool ok = m_callbacks.reload_mods(m_callbacks.user_data);
                                         return ok ? sim::DevCommandResult::Ok("ok: mods reloaded",
                                                                               R"({"reloaded":true})")
                                                   : sim::DevCommandResult::Err("mod reload failed");
                                     });

    (void)m_registry.RegisterCommand({.name = "lang",
                                      .category = "locale",
                                      .usage = "lang <bcp47>",
                                      .summary = "switch active locale",
                                      .mutates_state = true},
                                     [this](const sim::DevCommandContext& ctx) {
                                         StrView rest = ctx.args;
                                         const StrView tag = dev_parse::NextToken(rest);
                                         if (tag.empty() || m_callbacks.set_lang == nullptr) {
                                             return sim::DevCommandResult::Err("usage lang <bcp47>");
                                         }
                                         const bool ok = m_callbacks.set_lang(m_callbacks.user_data, tag);
                                         if (!ok) return sim::DevCommandResult::Err("invalid locale");
                                         ::core::json::Writer jw{};
                                         jw.BeginObject().Key("lang").value(tag).EndObject();
                                         return sim::DevCommandResult::Ok(std::format("ok: lang={}", tag), jw.Take());
                                     });

    const auto apply_vanilla = [this](bool flag, bool is_toggle) {
        m_diag.vanilla = flag;
        if (m_callbacks.set_vanilla != nullptr) {
            m_callbacks.set_vanilla(m_callbacks.user_data, flag);
        } else {
            HookSystem::SetVanillaMode(flag);
        }
        NotifyVisualDiag();
        ::core::json::Writer jw{};
        jw.BeginObject().Key("vanilla").value(flag).Key("mode").value(flag ? "vanilla" : "enhanced").EndObject();
        Str msg = is_toggle ? std::format("ok: ab_toggle mode={}", flag ? "vanilla" : "enhanced")
                            : std::format("ok: vanilla={}", flag ? "on" : "off");
        return sim::DevCommandResult::Ok(std::move(msg), jw.Take());
    };

    (void)m_registry.RegisterCommand({.name = "vanilla",
                                      .category = "render",
                                      .usage = "vanilla <on|off>",
                                      .summary = "toggle strict retail vanilla mode",
                                      .mutates_state = true},
                                     [apply_vanilla](const sim::DevCommandContext& ctx) {
                                         StrView rest = ctx.args;
                                         bool flag = false;
                                         if (!dev_parse::ParseBool(dev_parse::NextToken(rest), flag)) {
                                             return sim::DevCommandResult::Err("usage vanilla <on|off>");
                                         }
                                         return apply_vanilla(flag, false);
                                     });

    (void)m_registry.RegisterCommand(
        {.name = "ab_toggle",
         .category = "render",
         .usage = "ab_toggle",
         .summary = "toggle vanilla/enhanced A/B mode",
         .mutates_state = true},
        [this, apply_vanilla](const sim::DevCommandContext&) { return apply_vanilla(!m_diag.vanilla, true); });

    (void)m_registry.RegisterCommand(
        {.name = "occlusion",
         .category = "render",
         .usage = "occlusion <0..7|name> [strength] [softness]",
         .summary = "configure character occlusion silhouette",
         .mutates_state = true},
        [this](const sim::DevCommandContext& ctx) {
            StrView rest = ctx.args;
            const auto mode_opt = ParseOcclusionMode(dev_parse::NextToken(rest));
            if (!mode_opt) {
                return sim::DevCommandResult::Err(
                    "usage occlusion <0..7|off|rim|stipple|cutaway|glass|crystal|ink|contour> "
                    "[strength 0..1] [softness 0..1]");
            }
            m_diag.occlusion_mode = *mode_opt;
            if (const auto s = dev_parse::ParseF32(dev_parse::NextToken(rest)); s.has_value()) {
                m_diag.occlusion_strength = std::clamp<f32>(*s, 0.0f, 1.0f);
            }
            if (const auto sf = dev_parse::ParseF32(dev_parse::NextToken(rest)); sf.has_value()) {
                m_diag.occlusion_softness = std::clamp<f32>(*sf, 0.0f, 1.0f);
            }
            NotifyVisualDiag();
            return sim::DevCommandResult::Ok(std::format("ok: occlusion mode={} strength={:.2f} softness={:.2f}",
                                                         m_diag.occlusion_mode, m_diag.occlusion_strength,
                                                         m_diag.occlusion_softness),
                                             FormatDiagJson(m_diag));
        });

    (void)m_registry.RegisterCommand({.name = "wind",
                                      .category = "render",
                                      .usage = "wind <on|off|reduced>",
                                      .summary = "configure foliage wind mode",
                                      .mutates_state = true},
                                     [this](const sim::DevCommandContext& ctx) {
                                         StrView rest = ctx.args;
                                         const auto mode_opt = ParseWindMode(dev_parse::NextToken(rest));
                                         if (!mode_opt)
                                             return sim::DevCommandResult::Err("usage wind <on|off|reduced>");
                                         m_diag.wind_mode = *mode_opt;
                                         NotifyVisualDiag();
                                         return sim::DevCommandResult::Ok(
                                             std::format("ok: wind={}", WindModeName(m_diag.wind_mode)),
                                             FormatDiagJson(m_diag));
                                     });

    (void)m_registry.RegisterCommand({.name = "diag",
                                      .category = "render",
                                      .usage = "diag [status|reset|<flag> <on|off>]",
                                      .summary = "inspect or toggle visual diagnostic flags",
                                      .mutates_state = true},
                                     [this](const sim::DevCommandContext& ctx) {
                                         bool notify = false;
                                         auto res = HandleDiagCommand(m_diag, ctx.args, notify);
                                         if (notify) NotifyVisualDiag();
                                         return res;
                                     });
}

void DevBridge::RegisterDefaultPanels() {
    (void)m_registry.RegisterPanel(
        {.id = "status", .title = "World Status", .command = "status", .category = "inspect"});
    (void)m_registry.RegisterPanel({.id = "camera", .title = "Camera", .command = "camera", .category = "render"});
    (void)m_registry.RegisterPanel(
        {.id = "lighting", .title = "Lighting & Occlusion", .command = "lighting", .category = "render"});
    (void)m_registry.RegisterPanel({.id = "csm", .title = "Shadows / CSM", .command = "csm", .category = "render"});
    (void)m_registry.RegisterPanel({.id = "ecs", .title = "Scene / Actors", .command = "ecs", .category = "inspect"});
    (void)m_registry.RegisterPanel({.id = "party", .title = "Party Roster", .command = "party", .category = "party"});
    (void)m_registry.RegisterPanel(
        {.id = "metrics", .title = "Frame Metrics", .command = "metrics", .category = "perf"});
    (void)m_registry.RegisterPanel(
        {.id = "spell_preview", .title = "Spell Previewer", .command = "spell_preview info", .category = "sandbox"});
}

bool DevBridge::Execute(StrView command_line, char* out_reply, usize capacity, usize* out_size) {
    const DevReplySink reply{.buf = out_reply, .capacity = capacity, .out_size = out_size};
    const Str result = m_registry.Execute(command_line);
    return reply.Write(result);
}

void RegisterDevBridgeLuauApi(sim::LuauHost& luau, DevBridge& dev_bridge) {
    luau.RegisterHostFunction("bof3_dev", "exec",
                              [&dev_bridge](StrView, std::span<const sim::LuauScalar> args)
                                  -> ::core::Expected<std::vector<sim::LuauScalar>, Str> {
                                  const StrView cmd = ArgStr(args, 0u);
                                  if (cmd.empty()) return std::vector<sim::LuauScalar>{Str{"err: empty command"}};
                                  return std::vector<sim::LuauScalar>{dev_bridge.Registry().Execute(cmd)};
                              });

    luau.RegisterHostFunction(
        "bof3_dev", "register_command",
        [&dev_bridge](StrView mod_id,
                      std::span<const sim::LuauScalar> args) -> ::core::Expected<std::vector<sim::LuauScalar>, Str> {
            const Str name{ArgStr(args, 0u)};
            const Str expansion{ArgStr(args, 1u)};
            const Str summary{ArgStr(args, 2u)};
            const bool ok = dev_bridge.Registry().RegisterAlias(
                sim::DevCommandDesc{
                    .name = name, .category = "mod", .usage = name, .summary = summary, .source = Str{mod_id}},
                expansion);
            return std::vector<sim::LuauScalar>{ok};
        });

    luau.RegisterHostFunction(
        "bof3_dev", "register_panel",
        [&dev_bridge](StrView mod_id,
                      std::span<const sim::LuauScalar> args) -> ::core::Expected<std::vector<sim::LuauScalar>, Str> {
            const Str id{ArgStr(args, 0u)};
            const Str title{ArgStr(args, 1u)};
            const Str cmd{ArgStr(args, 2u)};
            const bool ok = dev_bridge.Registry().RegisterPanel(
                sim::DevPanelDesc{.id = id, .title = title, .command = cmd, .category = "mod", .source = Str{mod_id}});
            return std::vector<sim::LuauScalar>{ok};
        });

    luau.RegisterHostFunction("bof3_dev", "panels",
                              [&dev_bridge](StrView, std::span<const sim::LuauScalar>)
                                  -> ::core::Expected<std::vector<sim::LuauScalar>, Str> {
                                  return std::vector<sim::LuauScalar>{dev_bridge.Registry().ListPanelsJson()};
                              });
}

} // namespace bof3::bridge
