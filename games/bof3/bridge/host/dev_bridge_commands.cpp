#include <engine/core/json/json.hpp>

#include "dev_bridge_internal.hpp"
#include "games/bof3/bridge/host/dev_bridge.hpp"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/state/native_runtime.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

extern "C" {
#include "battle/records.h"
#include "engine/party/item/item.h"
#include "game/character.h"
#include "game/game.h"
#include "game/state.h"
#include "menu/save_data.h"
#include "scenario/flags.h"
#include "slus/data.h"
}

namespace bof3::bridge {
namespace {

using ::core::i32;
using ::core::u16;
using ::core::u32;
using ::core::u8;

[[nodiscard]] ::core::Opt<i32> ParseCasterId(StrView tok) noexcept {
    struct Entry {
        StrView name;
        i32 id;
    };
    static constexpr std::array<Entry, 12> kCasters{{
        {"ryu", CHAR_ID_RYU_YOUNG},
        {"ryu_adult", CHAR_ID_RYU_ADULT},
        {"adult_ryu", CHAR_ID_RYU_ADULT},
        {"nina", CHAR_ID_NINA_YOUNG},
        {"nina_adult", CHAR_ID_NINA_ADULT},
        {"adult_nina", CHAR_ID_NINA_ADULT},
        {"garr", CHAR_ID_GARR},
        {"teepo", CHAR_ID_TEEPO},
        {"rei", CHAR_ID_REI},
        {"momo", CHAR_ID_MOMO},
        {"peco", CHAR_ID_PECO},
        {"whelp", CHAR_ID_WHELP},
    }};
    for (const auto& entry : kCasters) {
        if (tok == entry.name) return entry.id;
    }
    return {};
}

struct SpellSandboxArgs {
    i32 caster_id = -1;
    u32 spell_id = 0u;
    u32 encounter_id = kDefaultSpellEncounterId;
    bool valid = false;
};

[[nodiscard]] SpellSandboxArgs ParseSpellSandboxArgs(StrView rest) noexcept {
    const StrView first = dev_parse::NextToken(rest);
    const StrView second = dev_parse::NextToken(rest);
    SpellSandboxArgs out{};
    ::core::Opt<u32> spell_opt{};
    if (const auto named_caster = ParseCasterId(first); named_caster.has_value()) {
        out.caster_id = *named_caster;
        spell_opt = dev_parse::ParseU32(second);
        out.encounter_id = dev_parse::ParseU32(dev_parse::NextToken(rest)).value_or(kDefaultSpellEncounterId);
    } else if (const StrView third = dev_parse::NextToken(rest); !third.empty()) {
        if (const auto num_caster = dev_parse::ParseU32(first);
            num_caster.has_value() && *num_caster <= CHAR_ID_WHELP) {
            out.caster_id = static_cast<i32>(*num_caster);
            spell_opt = dev_parse::ParseU32(second);
            out.encounter_id = dev_parse::ParseU32(third).value_or(kDefaultSpellEncounterId);
        }
    } else {
        spell_opt = dev_parse::ParseU32(first);
        out.encounter_id = dev_parse::ParseU32(second).value_or(kDefaultSpellEncounterId);
    }
    if (spell_opt.has_value() && *spell_opt != 0u && out.encounter_id != 0u && out.encounter_id < BATTLE_ENC_COUNT) {
        out.spell_id = *spell_opt;
        out.valid = true;
    }
    return out;
}

void WriteFlagBit(u8* buf, usize byte_len, u32 bit, bool on) noexcept {
    const usize idx = bit / ::core::kBitsPerByte;
    if (idx >= byte_len) return;
    const u8 mask = static_cast<u8>(1u << (bit % ::core::kBitsPerByte));
    if (on) {
        buf[idx] |= mask;
    } else {
        buf[idx] &= static_cast<u8>(~mask);
    }
}

void RegisterCardSaveCommand(sim::DevCommandRegistry& registry) {
    (void)registry.RegisterCommand({.name = "card_save",
                                    .category = "state",
                                    .usage = "card_save",
                                    .summary = "open the memory card save picker",
                                    .mutates_state = true},
                                   [](const sim::DevCommandContext& ctx) {
                                       if (!ctx.args.empty()) return sim::DevCommandResult::Err("usage card_save");
                                       if (!TryOpenCardSave())
                                           return sim::DevCommandResult::Err("card_save requires an idle field");
                                       return sim::DevCommandResult::Ok("ok: card save picker opened");
                                   });
}

template <class... Args>
sim::DevCommandResult CommandSuccess(const sim::DevCommandContext& ctx, const auto& fields,
                                     std::format_string<Args...> fmt, Args&&... args) {
    if (ctx.text_output) {
        const auto buffer = ctx.text_output->buffer;
        const DevReplySink reply{buffer.data(), buffer.size(), &ctx.text_output->formatted_bytes.emplace()};
        (void)reply.Format(fmt, std::forward<Args>(args)...);
        return {};
    }
    Str message = std::format(fmt, std::forward<Args>(args)...);
    if (!ctx.include_data) return sim::DevCommandResult::Ok(std::move(message));
    ::core::json::Writer data{};
    fields(data.BeginObject());
    data.EndObject();
    return sim::DevCommandResult::Ok(std::move(message), data.Take());
}

} // namespace

void DevBridge::RegisterSceneAndGameplayCommands() {
    RegisterCardSaveCommand(m_registry);
    (void)m_registry.RegisterCommand({.name = "warp",
                                      .category = "scene",
                                      .usage = "warp <area> [x z]",
                                      .summary = "warp to field area",
                                      .mutates_state = true},
                                     [this](const sim::DevCommandContext& ctx) { return CmdWarpOrScene(ctx); });
    (void)m_registry.RegisterCommand({.name = "scene",
                                      .category = "scene",
                                      .usage = "scene <area>",
                                      .summary = "load field area scene",
                                      .mutates_state = true},
                                     [this](const sim::DevCommandContext& ctx) { return CmdWarpOrScene(ctx); });
    (void)m_registry.RegisterCommand({.name = "enter_battle",
                                      .category = "battle",
                                      .usage = "enter_battle <enc_id>",
                                      .summary = "enter battle encounter",
                                      .mutates_state = true},
                                     [this](const sim::DevCommandContext& ctx) { return CmdEnterBattle(ctx); });
    (void)m_registry.RegisterCommand({.name = "boss",
                                      .category = "battle",
                                      .usage = "boss <0..34>",
                                      .summary = "jump to authentic boss encounter",
                                      .mutates_state = true},
                                     [this](const sim::DevCommandContext& ctx) { return CmdBoss(ctx); });
    (void)m_registry.RegisterCommand({.name = "spell_sandbox",
                                      .category = "sandbox",
                                      .usage = "spell_sandbox [caster] <spell> [enc]",
                                      .summary = "stage and cast an authentic battle spell",
                                      .mutates_state = true},
                                     [this](const sim::DevCommandContext& ctx) { return CmdSpellSandbox(ctx); });
    (void)m_registry.RegisterCommand({.name = "give_item",
                                      .category = "party",
                                      .usage = "give_item <cat> <id> [qty]",
                                      .summary = "add item to party inventory",
                                      .mutates_state = true},
                                     [](const sim::DevCommandContext& ctx) { return CmdGiveItem(ctx.args); });
    (void)m_registry.RegisterCommand({.name = "set_hp",
                                      .category = "party",
                                      .usage = "set_hp <slot> <hp>",
                                      .summary = "set active party member HP",
                                      .mutates_state = true},
                                     [](const sim::DevCommandContext& ctx) { return CmdSetHp(ctx.args); });
    (void)m_registry.RegisterCommand({.name = "party",
                                      .category = "party",
                                      .usage = "party [status|heal|set_hp <slot> <hp>]",
                                      .summary = "inspect or mutate party roster",
                                      .mutates_state = true},
                                     [](const sim::DevCommandContext& ctx) { return CmdParty(ctx.args); });
    (void)m_registry.RegisterCommand({.name = "flag",
                                      .category = "state",
                                      .usage = "flag <get|set|clear> <scenario|event> <bit> [scenario_id]",
                                      .summary = "inspect or mutate scenario/event flags",
                                      .mutates_state = true},
                                     &DevBridge::CmdFlag);
}

void DevBridge::RegisterInspectionCommands() {
    (void)m_registry.RegisterCommand({.name = "camera",
                                      .category = "render",
                                      .usage = "camera [status|offset_y <val>|reset]",
                                      .summary = "inspect or adjust camera vertical offset",
                                      .mutates_state = true},
                                     [this](const sim::DevCommandContext& ctx) { return CmdCamera(ctx.args); });
    (void)m_registry.RegisterCommand({.name = "lighting",
                                      .category = "render",
                                      .usage = "lighting [status|on|off|ao <on|off>|reflections <on|off>|reset]",
                                      .summary = "inspect or toggle lighting diagnostics",
                                      .mutates_state = true},
                                     [this](const sim::DevCommandContext& ctx) { return CmdLighting(ctx.args); });
    (void)m_registry.RegisterCommand({.name = "csm",
                                      .category = "render",
                                      .usage = "csm [status|shadows <on|off>|debug <on|off>|reset]",
                                      .summary = "inspect or toggle shadow/CSM diagnostics",
                                      .mutates_state = true},
                                     [this](const sim::DevCommandContext& ctx) { return CmdCsm(ctx.args); });
    (void)m_registry.RegisterCommand(
        {.name = "ecs", .category = "inspect", .usage = "ecs", .summary = "inspect live scene entities and actors"},
        [this](const sim::DevCommandContext&) { return CmdEcs(); });
    (void)m_registry.RegisterCommand({.name = "metrics",
                                      .category = "perf",
                                      .usage = "metrics",
                                      .summary = "inspect frame, primitive, and cache counters"},
                                     [this](const sim::DevCommandContext&) { return CmdMetrics(); });
    (void)m_registry.RegisterCommand({.name = "snapshot",
                                      .category = "state",
                                      .usage = "snapshot [status|crc]",
                                      .summary = "inspect runtime snapshot digest and coordinates"},
                                     [this](const sim::DevCommandContext&) { return CmdSnapshot(); });
}

void DevBridge::RegisterSpellCommands() {
    (void)m_registry.RegisterCommand({.name = "spell_catalog",
                                      .category = "sandbox",
                                      .usage = "spell_catalog [start] [end] [--json]",
                                      .summary = "inspect canonical 228-entry spell capture catalog"},
                                     [this](const sim::DevCommandContext& ctx) { return CmdSpellCatalog(ctx.args); });
    (void)m_registry.RegisterCommand({.name = "spell_preview",
                                      .category = "sandbox",
                                      .usage = "spell_preview <list|next|prev|select <id>|cast|info> [--json]",
                                      .summary = "drive the interactive Spell Previewer",
                                      .mutates_state = true},
                                     [this](const sim::DevCommandContext& ctx) { return CmdSpellPreview(ctx.args); });
}

sim::DevCommandResult DevBridge::CmdWarpOrScene(const sim::DevCommandContext& ctx) {
    const StrView verb = ctx.verb;
    StrView rest = ctx.args;
    if (!SceneTransitionController::CanAcceptFieldWarp()) {
        return sim::DevCommandResult::Err("scene/warp requires active field gameplay");
    }
    const auto area_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
    if (!area_opt || *area_opt >= kMaxAreaCount) {
        return sim::DevCommandResult::Err(verb == "scene" ? "usage scene <area 0..199>"
                                                          : "usage warp <area 0..199> [x z]");
    }
    const i32 px = (verb == "warp") ? dev_parse::ParseI32(dev_parse::NextToken(rest)).value_or(-1) : -1;
    const i32 pz = (verb == "warp") ? dev_parse::ParseI32(dev_parse::NextToken(rest)).value_or(-1) : -1;
    if (!m_transitions.RequestWarp(*area_opt, px, pz)) {
        return sim::DevCommandResult::Err("warp rejected");
    }
    const auto fields = [&](auto& data) { data.Key("area").value(*area_opt).Key("x").value(px).Key("z").value(pz); };
    return CommandSuccess(ctx, fields, "ok: {} area={}", verb, *area_opt);
}

sim::DevCommandResult DevBridge::CmdEnterBattle(const sim::DevCommandContext& ctx) {
    StrView rest = ctx.args;
    if (!SceneTransitionController::CanAcceptFieldWarp()) {
        return sim::DevCommandResult::Err("enter_battle requires active field gameplay");
    }
    const auto enc_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
    if (!enc_opt || *enc_opt == 0u || *enc_opt >= BATTLE_ENC_COUNT) {
        return sim::DevCommandResult::Err("usage enter_battle <enc_id>");
    }
    if (!m_transitions.RequestEncounter(*enc_opt)) return sim::DevCommandResult::Err("enter_battle rejected");
    const auto fields = [&](auto& data) { data.Key("encounter_id").value(*enc_opt); };
    return CommandSuccess(ctx, fields, "ok: enter_battle enc={}", *enc_opt);
}

sim::DevCommandResult DevBridge::CmdBoss(const sim::DevCommandContext& ctx) {
    StrView rest = ctx.args;
    const auto boss_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
    if (!boss_opt || *boss_opt >= kAuthenticBossCount) return sim::DevCommandResult::Err("usage boss <0..34>");
    if (!SceneTransitionController::CanAcceptSandboxTransition()) {
        return sim::DevCommandResult::Err("boss requires active field or battle gameplay");
    }
    u32 enc = 0u;
    u32 area = 0u;
    if (!m_transitions.RequestBoss(*boss_opt, enc, area)) {
        return sim::DevCommandResult::Err("boss transition rejected");
    }
    const auto fields = [&](auto& data) {
        data.Key("boss").value(*boss_opt).Key("encounter_id").value(enc).Key("area").value(area);
    };
    if (area != 0u) return CommandSuccess(ctx, fields, "ok: boss={} enc={} area={}", *boss_opt, enc, area);
    return CommandSuccess(ctx, fields, "ok: boss={} enc={}", *boss_opt, enc);
}

sim::DevCommandResult DevBridge::CmdSpellSandbox(const sim::DevCommandContext& ctx) {
    if (!SceneTransitionController::CanAcceptSandboxTransition()) {
        return sim::DevCommandResult::Err("spell_sandbox requires active field or battle gameplay");
    }
    const SpellSandboxArgs args = ParseSpellSandboxArgs(ctx.args);
    if (!args.valid) return sim::DevCommandResult::Err("usage spell_sandbox [caster] <spell_id> [enc_id]");
    u32 area = 0u;
    if (!m_transitions.RequestSpellSandbox(args.caster_id, args.spell_id, args.encounter_id, area)) {
        return sim::DevCommandResult::Err("spell_sandbox rejected");
    }
    const auto fields = [&](auto& data) {
        data.Key("caster_id")
            .value(args.caster_id)
            .Key("spell_id")
            .value(args.spell_id)
            .Key("encounter_id")
            .value(args.encounter_id)
            .Key("area")
            .value(area);
    };
    if (area != 0u) {
        return CommandSuccess(ctx, fields, "ok: spell_sandbox caster={} spell={} enc={} area={}", args.caster_id,
                              args.spell_id, args.encounter_id, area);
    }
    return CommandSuccess(ctx, fields, "ok: spell_sandbox caster={} spell={} enc={}", args.caster_id, args.spell_id,
                          args.encounter_id);
}

sim::DevCommandResult DevBridge::CmdGiveItem(StrView rest) {
    const auto cat_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
    const auto id_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
    const u32 qty = std::clamp<u32>(dev_parse::ParseU32(dev_parse::NextToken(rest)).value_or(1u), 1u, 99u);
    if (!cat_opt || !id_opt) return sim::DevCommandResult::Err("usage give_item <category> <item_id> [qty]");
    const int added = Item_Add(static_cast<u8>(*cat_opt), static_cast<u8>(*id_opt), static_cast<u8>(qty), 0);
    if (added == 0) return sim::DevCommandResult::Err("full");
    ::core::json::Writer w{};
    w.BeginObject().Key("category").value(*cat_opt).Key("item_id").value(*id_opt).Key("qty").value(qty).EndObject();
    return sim::DevCommandResult::Ok(std::format("ok: give_item cat={} id={} qty={}", *cat_opt, *id_opt, qty),
                                     w.Take());
}

sim::DevCommandResult DevBridge::CmdSetHp(StrView rest) {
    const auto slot_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
    const auto hp_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
    if (!slot_opt || !hp_opt || *slot_opt >= PARTY_SLOT_COUNT) {
        return sim::DevCommandResult::Err("usage set_hp <slot 0..2> <hp>");
    }
    auto& chr = g_Game.members[*slot_opt].chr;
    const u16 max_hp = std::max<u16>(chr.stats.max_hp, 1u);
    chr.hp = static_cast<u16>(std::min<u32>(*hp_opt, max_hp));
    ::core::json::Writer w{};
    w.BeginObject().Key("slot").value(*slot_opt).Key("hp").value(chr.hp).Key("max_hp").value(max_hp).EndObject();
    return sim::DevCommandResult::Ok(std::format("ok: set_hp slot={} hp={}", *slot_opt, chr.hp), w.Take());
}

sim::DevCommandResult DevBridge::CmdParty(StrView rest) {
    const StrView sub = dev_parse::NextToken(rest);
    if (sub == "set_hp") return CmdSetHp(rest);
    if (sub == "heal") {
        for (auto& member : g_Game.members) {
            auto& chr = member.chr;
            if (chr.stats.max_hp > 0u) chr.hp = chr.stats.max_hp;
            if (chr.stats.max_ap > 0u) chr.ap = chr.stats.max_ap;
        }
    }
    const WorldState w = ReadWorldState();
    ::core::json::Writer jw{};
    jw.BeginObject().Key("count").value(w.party_count).Key("zenny").value(w.zenny).Key("members").BeginArray();
    for (u32 i = 0u; i < w.party_count && i < kWorldPartyCapacity; ++i) {
        const auto& m = w.party[i];
        jw.BeginObject()
            .Key("slot")
            .value(i)
            .Key("id")
            .value(m.id)
            .Key("level")
            .value(m.level)
            .Key("hp")
            .value(m.hp)
            .Key("max_hp")
            .value(m.max_hp)
            .Key("ap")
            .value(m.ap)
            .Key("max_ap")
            .value(m.max_ap)
            .Key("status")
            .value(m.status)
            .EndObject();
    }
    jw.EndArray().EndObject();
    return sim::DevCommandResult::Ok(std::format("ok: party count={} zenny={}", w.party_count, w.zenny), jw.Take());
}

sim::DevCommandResult DevBridge::CmdFlag(const sim::DevCommandContext& ctx) {
    StrView rest = ctx.args;
    const StrView op = dev_parse::NextToken(rest);
    const StrView bank = dev_parse::NextToken(rest);
    const auto bit_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
    if ((op != "get" && op != "set" && op != "clear") || (bank != "scenario" && bank != "event") || !bit_opt) {
        return sim::DevCommandResult::Err("usage flag <get|set|clear> <scenario|event> <bit> [scenario_id]");
    }
    u8* target = nullptr;
    usize byte_len = 0u;
    u32 scenario_id = 0u;
    if (bank == "event") {
        if (*bit_opt >= static_cast<u32>(SCENE_EVENT_FLAG_BYTES * ::core::kBitsPerByte)) {
            return sim::DevCommandResult::Err("event flag bit out of range");
        }
        target = g_SaveData.scene_event_flags;
        byte_len = SCENE_EVENT_FLAG_BYTES;
    } else {
        scenario_id = dev_parse::ParseU32(dev_parse::NextToken(rest))
                          .value_or(static_cast<u32>(std::max<i32>(ReadWorldState().scenario_id, 0)));
        if (scenario_id >= SCENARIO_COUNT ||
            *bit_opt >= static_cast<u32>(SCENE_FLAG_ROW_BYTES * ::core::kBitsPerByte)) {
            return sim::DevCommandResult::Err("scenario flag index out of range");
        }
        target = g_SaveData.scene_flag_rows[scenario_id];
        byte_len = SCENE_FLAG_ROW_BYTES;
    }
    if (op == "set") WriteFlagBit(target, byte_len, *bit_opt, true);
    if (op == "clear") WriteFlagBit(target, byte_len, *bit_opt, false);
    const usize byte_idx = *bit_opt / ::core::kBitsPerByte;
    const bool value =
        byte_idx < byte_len && (target[byte_idx] & static_cast<u8>(1u << (*bit_opt % ::core::kBitsPerByte))) != 0u;
    const auto fields = [&](auto& data) {
        data.Key("bank")
            .value(bank)
            .Key("scenario_id")
            .value(scenario_id)
            .Key("bit")
            .value(*bit_opt)
            .Key("value")
            .value(value);
    };
    return CommandSuccess(ctx, fields, "ok: flag {}[{}]={}", bank, *bit_opt, value ? 1 : 0);
}

sim::DevCommandResult DevBridge::CmdCamera(StrView rest) const {
    const StrView sub = dev_parse::NextToken(rest);
    if (sub == "offset_y") {
        const auto off = dev_parse::ParseI32(dev_parse::NextToken(rest));
        if (!off) return sim::DevCommandResult::Err("usage camera offset_y <int>");
        constexpr i32 kCameraOffsetLimit = 2048;
        g_AreaCameraOffsetY = static_cast<s16>(std::clamp<i32>(*off, -kCameraOffsetLimit, kCameraOffsetLimit));
    } else if (sub == "reset") {
        g_AreaCameraOffsetY = 0;
    } else if (!sub.empty() && sub != "status") {
        return sim::DevCommandResult::Err("usage camera [status|offset_y <val>|reset]");
    }
    DevCameraSnapshot cam{};
    if (m_callbacks.query_camera != nullptr) {
        (void)m_callbacks.query_camera(m_callbacks.user_data, cam);
    }
    cam.camera_offset_y = g_AreaCameraOffsetY;
    const std::pair<StrView, ::core::f32> cam_floats[] = {
        {"cam_x", cam.cam_x}, {"cam_y", cam.cam_y}, {"cam_yaw", cam.cam_yaw}};
    const std::pair<StrView, i32> cam_ints[] = {{"camera_offset_y", cam.camera_offset_y},
                                                {"area_id", static_cast<i32>(cam.area_id)},
                                                {"stage_anchor", cam.stage_anchor},
                                                {"stage_top", static_cast<i32>(cam.stage_top)},
                                                {"combatant_count", static_cast<i32>(cam.combatant_count)}};
    ::core::json::Writer jw{};
    jw.BeginObject();
    for (const auto& [k, v] : cam_floats) jw.Key(k).value(v);
    for (const auto& [k, v] : cam_ints) jw.Key(k).value(v);
    jw.EndObject();
    return sim::DevCommandResult::Ok(std::format("ok: camera x={:.2f} y={:.2f} yaw={:.2f} offset_y={} area={}",
                                                 cam.cam_x, cam.cam_y, cam.cam_yaw, cam.camera_offset_y, cam.area_id),
                                     jw.Take());
}

sim::DevCommandResult DevBridge::CmdLighting(StrView rest) {
    const StrView sub = dev_parse::NextToken(rest);
    bool changed = false;
    if (sub == "on" || sub == "off") {
        m_diag.lighting_enabled = (sub == "on");
        changed = true;
    } else if (sub == "ao" || sub == "reflections") {
        bool flag = false;
        if (!dev_parse::ParseBool(dev_parse::NextToken(rest), flag)) {
            return sim::DevCommandResult::Err("usage lighting <ao|reflections> <on|off>");
        }
        if (sub == "ao") {
            m_diag.ao_enabled = flag;
        } else {
            m_diag.reflections_enabled = flag;
        }
        changed = true;
    } else if (sub == "reset") {
        m_diag.lighting_enabled = true;
        m_diag.ao_enabled = true;
        m_diag.reflections_enabled = true;
        changed = true;
    } else if (!sub.empty() && sub != "status") {
        return sim::DevCommandResult::Err("usage lighting [status|on|off|ao <on|off>|reflections <on|off>|reset]");
    }
    if (changed) NotifyVisualDiag();
    ::core::json::Writer jw{};
    jw.BeginObject()
        .Key("lighting")
        .value(m_diag.lighting_enabled)
        .Key("ao")
        .value(m_diag.ao_enabled)
        .Key("reflections")
        .value(m_diag.reflections_enabled)
        .Key("occlusion_mode")
        .value(m_diag.occlusion_mode)
        .EndObject();
    return sim::DevCommandResult::Ok(std::format("ok: lighting={} ao={} reflections={} occ={}",
                                                 m_diag.lighting_enabled ? 1 : 0, m_diag.ao_enabled ? 1 : 0,
                                                 m_diag.reflections_enabled ? 1 : 0, m_diag.occlusion_mode),
                                     jw.Take());
}

sim::DevCommandResult DevBridge::CmdCsm(StrView rest) {
    const StrView sub = dev_parse::NextToken(rest);
    bool changed = false;
    if (sub == "shadows" || sub == "debug") {
        bool flag = false;
        if (!dev_parse::ParseBool(dev_parse::NextToken(rest), flag)) {
            return sim::DevCommandResult::Err("usage csm <shadows|debug> <on|off>");
        }
        if (sub == "shadows") {
            m_diag.shadows_enabled = flag;
        } else {
            m_diag.debug_shadow = flag;
        }
        changed = true;
    } else if (sub == "reset") {
        m_diag.shadows_enabled = true;
        m_diag.debug_shadow = false;
        changed = true;
    } else if (!sub.empty() && sub != "status") {
        return sim::DevCommandResult::Err("usage csm [status|shadows <on|off>|debug <on|off>|reset]");
    }
    if (changed) NotifyVisualDiag();
    ::core::json::Writer jw{};
    jw.BeginObject()
        .Key("shadows_enabled")
        .value(m_diag.shadows_enabled)
        .Key("debug_shadow")
        .value(m_diag.debug_shadow)
        .Key("vanilla")
        .value(m_diag.vanilla)
        .EndObject();
    return sim::DevCommandResult::Ok(std::format("ok: csm shadows={} debug={} vanilla={}",
                                                 m_diag.shadows_enabled ? 1 : 0, m_diag.debug_shadow ? 1 : 0,
                                                 m_diag.vanilla ? 1 : 0),
                                     jw.Take());
}

sim::DevCommandResult DevBridge::CmdEcs() const {
    const WorldState w = ReadWorldState();
    DevCameraSnapshot cam{};
    if (m_callbacks.query_camera != nullptr) (void)m_callbacks.query_camera(m_callbacks.user_data, cam);
    ::core::json::Writer jw{};
    jw.BeginObject()
        .Key("party_count")
        .value(w.party_count)
        .Key("enemy_count")
        .value(w.enemy_count)
        .Key("combatants")
        .value(cam.combatant_count)
        .Key("has_battle")
        .value(w.has_battle)
        .Key("has_position")
        .value(w.has_position)
        .Key("area_id")
        .value(w.area_id)
        .EndObject();
    return sim::DevCommandResult::Ok(std::format("ok: ecs party={} enemies={} combatants={} area={}", w.party_count,
                                                 w.enemy_count, cam.combatant_count, w.area_id),
                                     jw.Take());
}

sim::DevCommandResult DevBridge::CmdMetrics() const {
    const WorldState w = ReadWorldState();
    DevMetricsSnapshot m{};
    if (m_callbacks.query_metrics != nullptr) (void)m_callbacks.query_metrics(m_callbacks.user_data, m);
    ::core::json::Writer jw{};
    jw.BeginObject()
        .Key("frame")
        .value(m.frame_counter)
        .Key("ticks")
        .value(m.tick_count)
        .Key("reloads")
        .value(m.reload_count)
        .Key("primitives")
        .value(m.primitive_count)
        .Key("tex_hits")
        .value(m.tex_cache_hits)
        .Key("tex_uploads")
        .value(m.tex_cache_uploads)
        .Key("tex_size")
        .value(m.tex_cache_size)
        .Key("party")
        .value(w.party_count)
        .Key("enemies")
        .value(w.enemy_count)
        .Key("vanilla")
        .value(m_diag.vanilla)
        .EndObject();
    return sim::DevCommandResult::Ok(std::format("ok: metrics frame={} ticks={} prims={} tex_hits={} tex_uploads={}",
                                                 m.frame_counter, m.tick_count, m.primitive_count, m.tex_cache_hits,
                                                 m.tex_cache_uploads),
                                     jw.Take());
}

sim::DevCommandResult DevBridge::CmdSnapshot() const {
    const WorldState w = ReadWorldState();
    DevMetricsSnapshot m{};
    if (m_callbacks.query_metrics != nullptr) (void)m_callbacks.query_metrics(m_callbacks.user_data, m);
    ::core::json::Writer jw{};
    jw.BeginObject()
        .Key("state_crc")
        .value(m.state_crc)
        .Key("ticks")
        .value(m.tick_count)
        .Key("area")
        .value(w.area_id)
        .Key("rng")
        .value(w.rng_state)
        .Key("zenny")
        .value(w.zenny)
        .EndObject();
    return sim::DevCommandResult::Ok(
        std::format("ok: snapshot crc={} ticks={} area={} rng={}", m.state_crc, m.tick_count, w.area_id, w.rng_state),
        jw.Take());
}

sim::DevCommandResult DevBridge::CmdSpellCatalog(StrView rest) {
    const u32 start_id = dev_parse::ParseU32(dev_parse::NextToken(rest)).value_or(0u);
    const u32 end_id = dev_parse::ParseU32(dev_parse::NextToken(rest)).value_or(kRetailAbilityCount - 1u);
    if (start_id >= kRetailAbilityCount || end_id >= kRetailAbilityCount || start_id > end_id) {
        return sim::DevCommandResult::Err("usage spell_catalog [start 0..227] [end 0..227]");
    }
    return sim::DevCommandResult::Ok(
        std::format("ok: spell_catalog count={} range={}..{}", end_id - start_id + 1u, start_id, end_id),
        m_spell_catalog.FormatCatalogJson(start_id, end_id));
}

sim::DevCommandResult DevBridge::CmdSpellPreview(StrView rest) {
    const StrView action = dev_parse::NextToken(rest);
    if (action.empty() || action == "info") {
        return sim::DevCommandResult::Ok("ok: " + m_spell_catalog.FormatPreviewSummary(),
                                         m_spell_catalog.FormatEntryJson(m_spell_catalog.Selected()));
    }
    if (action == "list") {
        const u32 start_id = dev_parse::ParseU32(dev_parse::NextToken(rest)).value_or(0u);
        const u32 end_id = dev_parse::ParseU32(dev_parse::NextToken(rest))
                               .value_or(std::min<u32>(start_id + 15u, kRetailAbilityCount - 1u));
        return sim::DevCommandResult::Ok(std::format("ok: spell_preview list {}..{}", start_id, end_id),
                                         m_spell_catalog.FormatCatalogJson(start_id, end_id));
    }
    if (action == "next") {
        const auto& e = m_spell_catalog.StepNext();
        return sim::DevCommandResult::Ok("ok: " + m_spell_catalog.FormatPreviewSummary(),
                                         m_spell_catalog.FormatEntryJson(e));
    }
    if (action == "prev") {
        const auto& e = m_spell_catalog.StepPrev();
        return sim::DevCommandResult::Ok("ok: " + m_spell_catalog.FormatPreviewSummary(),
                                         m_spell_catalog.FormatEntryJson(e));
    }
    if (action == "select") {
        const auto id_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
        if (!id_opt || !m_spell_catalog.Select(*id_opt)) {
            return sim::DevCommandResult::Err("usage spell_preview select <0..227>");
        }
        return sim::DevCommandResult::Ok("ok: " + m_spell_catalog.FormatPreviewSummary(),
                                         m_spell_catalog.FormatEntryJson(m_spell_catalog.Selected()));
    }
    if (action == "cast") {
        const auto& e = m_spell_catalog.Selected();
        if (e.spell_id == 0u) return sim::DevCommandResult::Err("cannot cast spell_id 0 (none)");
        if (!SceneTransitionController::CanAcceptSandboxTransition()) {
            return sim::DevCommandResult::Err("spell_preview cast requires active field or battle gameplay");
        }
        u32 area = e.area_id;
        if (!m_transitions.RequestSpellSandbox(e.caster_id, e.spell_id, e.encounter_id, area)) {
            return sim::DevCommandResult::Err("spell_preview cast rejected");
        }
        return sim::DevCommandResult::Ok(
            std::format("ok: spell_preview cast spell={} enc={} area={}", e.spell_id, e.encounter_id, area),
            m_spell_catalog.FormatEntryJson(e));
    }
    return sim::DevCommandResult::Err("usage spell_preview <list|next|prev|select <id>|cast|info>");
}

} // namespace bof3::bridge
