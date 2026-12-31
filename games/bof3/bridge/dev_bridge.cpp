#include "games/bof3/bridge/dev_bridge.hpp"

#include "games/bof3/bridge/hook_bridge.hpp"
#include "games/bof3/bridge/native_runtime.hpp"
#include "games/bof3/bridge/port.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <format>

extern "C" {
#include "area/area.h"
#include "battle/records.h"
#include "engine/party/item/item.h"
#include "engine/state/battle/battle.h"
#include "engine/state/mode/mode.h"
#include "game/character.h"
#include "game/game.h"
#include "game/item.h"
#include "game/state.h"
#include "match/bss_aliases.h"
#include "menu/save_data.h"
#include "slus/data.h"
#include "slus/exports.h"
#include "slus/system.h"
#include "sys/sched.h"
}

namespace bof3::bridge {
namespace {

constexpr i32 kDevPositionFixedShift = 16;
constexpr i32 kDevPendingTimeoutTicks = 240;

[[nodiscard]] bool WriteReply(StrView text, char* out_buf, usize capacity, usize* out_size) noexcept {
    if (out_size != nullptr) *out_size = text.size();
    if (out_buf == nullptr || capacity == 0u) return false;
    const usize n = std::min(text.size(), capacity - 1u);
    if (n > 0u) std::memcpy(out_buf, text.data(), n);
    out_buf[n] = '\0';
    return text.size() < capacity;
}

[[nodiscard]] StrView NextToken(StrView& rest) noexcept {
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1u);
    const usize sp = rest.find_first_of(" \t");
    const StrView tok = sp == StrView::npos ? rest : rest.substr(0u, sp);
    rest = sp == StrView::npos ? StrView{} : rest.substr(sp);
    return tok;
}

[[nodiscard]] ::core::Opt<u32> ParseU32(StrView tok) noexcept {
    if (tok.empty()) return {};
    u32 val = 0u;
    const auto [ptr, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), val);
    if (ec != std::errc{} || ptr != tok.data() + tok.size()) return {};
    return val;
}

[[nodiscard]] ::core::Opt<i32> ParseI32(StrView tok) noexcept {
    if (tok.empty()) return {};
    i32 val = 0;
    const auto [ptr, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), val);
    if (ec != std::errc{} || ptr != tok.data() + tok.size()) return {};
    return val;
}

[[nodiscard]] bool ParseBool(StrView tok, bool& out) noexcept {
    if (tok == "on" || tok == "1" || tok == "true") {
        out = true;
        return true;
    }
    if (tok == "off" || tok == "0" || tok == "false") {
        out = false;
        return true;
    }
    return false;
}

void ApplyImmediateWarp(u32 area_id, i32 x, i32 z) {
    const u32 tx = static_cast<u32>((x >= 0 ? x : 16) << kDevPositionFixedShift);
    const u32 tz = static_cast<u32>((z >= 0 ? z : 16) << kDevPositionFixedShift);
    Game_RequestAreaChange(static_cast<u16>(area_id), tx, tz, 0u);
}

void ArmSandboxSpell(u32 spell_id) {
    if (g_GameMode != GAME_MODE_BATTLE || g_Battle.party_count == 0u || g_Battle.enemy_count == 0u) return;
    auto& caster = g_Game.members[0].chr;
    caster.stats.max_hp = std::max<u16>(caster.stats.max_hp, 999);
    caster.hp = caster.stats.max_hp;
    caster.stats.max_ap = std::max<u16>(caster.stats.max_ap, 999);
    caster.ap = caster.stats.max_ap;
    auto& foe = g_BattleEnemyBattlers[0];
    foe.stats.max_hp = std::max<u16>(foe.stats.max_hp, 9999);
    foe.hp = foe.stats.max_hp;
    g_Battle.turn_cursor = 0;
    g_Battle.turn_count = 1;
    g_Battle.turn_order[0] = 0;
    auto& cmd = g_Game.members[0].u.turn.command;
    cmd.type = BATTLE_ACTION_ABILITY;
    cmd.id = static_cast<u8>(spell_id);
    cmd.target = BATTLE_PARTY_CHARACTERS_COUNT;
    g_Battle.flags |= BATTLE_STATE_COMMAND_ARMED;
}

} // namespace

void DevBridge::TickPending() {
    if (m_pending.kind == PendingDevAction::Kind::None) return;
    if (--m_pending.ticks_remaining <= 0) {
        m_pending = {};
        return;
    }

    if (m_pending.kind == PendingDevAction::Kind::Warp) {
        if (g_GameArea.area_id == m_pending.area_id) m_pending = {};
        return;
    }

    if (m_pending.kind == PendingDevAction::Kind::EnterBattle) {
        if (g_GameMode == GAME_MODE_BATTLE) m_pending = {};
        return;
    }

    if (m_pending.kind == PendingDevAction::Kind::SpellSandbox) {
        if (g_GameMode == GAME_MODE_BATTLE && g_Battle.phase.mode == BATTLE_MODE_COMMANDS &&
            g_Battle.enemy_count > 0u && g_Battle.party_count > 0u) {
            ArmSandboxSpell(m_pending.spell_id);
            m_pending = {};
        }
    }
}

bool DevBridge::Execute(StrView command_line, char* out_reply, usize capacity, usize* out_size) {
    StrView rest = command_line;
    const StrView verb = NextToken(rest);
    if (verb.empty()) return WriteReply("err: empty command", out_reply, capacity, out_size);

    if (verb == "help") {
        return WriteReply("commands: help status warp <area> [x z] enter_battle <enc_id> spell_sandbox <spell> [enc] "
                          "give_item <cat> <id> [qty] set_hp <slot> <hp> reload_mods vanilla <on|off> lang <bcp47>",
                          out_reply, capacity, out_size);
    }

    if (verb == "status") {
        const WorldState w = ReadWorldState();
        return WriteReply(std::format("mode={} area={} frame={} scene={} step={} party={} enemies={} zenny={} "
                                      "vanilla={}",
                                      w.game_mode, w.area_id, w.frame_count, w.scenario_id, w.scenario_step,
                                      w.party_count, w.enemy_count, w.zenny, HookSystem::IsVanillaMode() ? 1 : 0),
                          out_reply, capacity, out_size);
    }

    if (verb == "warp") {
        if (g_SysThreads[0].entry != Game_UpdateMain || g_GameMode != GAME_MODE_FIELD) {
            return WriteReply("err: warp requires active field gameplay", out_reply, capacity, out_size);
        }
        const auto area_opt = ParseU32(NextToken(rest));
        if (!area_opt || *area_opt >= AREA_COUNT) {
            return WriteReply("err: usage warp <area 0..199> [x z]", out_reply, capacity, out_size);
        }
        const i32 px = ParseI32(NextToken(rest)).value_or(-1);
        const i32 pz = ParseI32(NextToken(rest)).value_or(-1);
        ApplyImmediateWarp(*area_opt, px, pz);
        m_pending = {
            .kind = PendingDevAction::Kind::Warp,
            .area_id = *area_opt,
            .pos_x = px,
            .pos_z = pz,
            .ticks_remaining = kDevPendingTimeoutTicks,
        };
        return WriteReply(std::format("ok: warp area={}", *area_opt), out_reply, capacity, out_size);
    }

    if (verb == "enter_battle") {
        if (g_SysThreads[0].entry != Game_UpdateMain || g_GameMode != GAME_MODE_FIELD) {
            return WriteReply("err: enter_battle requires active field gameplay", out_reply, capacity, out_size);
        }
        const auto enc_opt = ParseU32(NextToken(rest));
        if (!enc_opt || *enc_opt == 0u || *enc_opt >= BATTLE_ENC_COUNT) {
            return WriteReply("err: usage enter_battle <enc_id>", out_reply, capacity, out_size);
        }
        g_Battle.encounter = static_cast<u16>(*enc_opt);
        g_GameEntrySubstate = 0;
        g_GameMode = GAME_MODE_BATTLE;
        m_pending = {
            .kind = PendingDevAction::Kind::EnterBattle,
            .encounter_id = *enc_opt,
            .ticks_remaining = kDevPendingTimeoutTicks,
        };
        return WriteReply(std::format("ok: enter_battle enc={}", *enc_opt), out_reply, capacity, out_size);
    }

    if (verb == "spell_sandbox") {
        if (g_SysThreads[0].entry != Game_UpdateMain ||
            (g_GameMode != GAME_MODE_FIELD && g_GameMode != GAME_MODE_BATTLE)) {
            return WriteReply("err: spell_sandbox requires active field or battle gameplay", out_reply, capacity,
                              out_size);
        }
        const auto spell_opt = ParseU32(NextToken(rest));
        if (!spell_opt || *spell_opt == 0u) {
            return WriteReply("err: usage spell_sandbox <spell_id> [enc_id]", out_reply, capacity, out_size);
        }
        const u32 enc = ParseU32(NextToken(rest)).value_or(36u);
        g_Battle.encounter = static_cast<u16>(enc);
        g_GameEntrySubstate = 0;
        g_GameMode = GAME_MODE_BATTLE;
        m_pending = {
            .kind = PendingDevAction::Kind::SpellSandbox,
            .encounter_id = enc,
            .spell_id = *spell_opt,
            .ticks_remaining = kDevPendingTimeoutTicks,
        };
        return WriteReply(std::format("ok: spell_sandbox spell={} enc={}", *spell_opt, enc), out_reply, capacity,
                          out_size);
    }

    if (verb == "give_item") {
        const auto cat_opt = ParseU32(NextToken(rest));
        const auto id_opt = ParseU32(NextToken(rest));
        const u32 qty = std::clamp<u32>(ParseU32(NextToken(rest)).value_or(1u), 1u, 99u);
        if (!cat_opt || !id_opt) {
            return WriteReply("err: usage give_item <category> <item_id> [qty]", out_reply, capacity, out_size);
        }
        const int added = Item_Add(static_cast<u8>(*cat_opt), static_cast<u8>(*id_opt), static_cast<u8>(qty), 0);
        return WriteReply(added != 0 ? std::format("ok: give_item cat={} id={} qty={}", *cat_opt, *id_opt, qty)
                                     : "err: full",
                          out_reply, capacity, out_size);
    }

    if (verb == "set_hp") {
        const auto slot_opt = ParseU32(NextToken(rest));
        const auto hp_opt = ParseU32(NextToken(rest));
        if (!slot_opt || !hp_opt || *slot_opt >= PARTY_SLOT_COUNT) {
            return WriteReply("err: usage set_hp <slot 0..2> <hp>", out_reply, capacity, out_size);
        }
        auto& chr = g_Game.members[*slot_opt].chr;
        const u16 max_hp = std::max<u16>(chr.stats.max_hp, 1u);
        chr.hp = static_cast<u16>(std::min<u32>(*hp_opt, max_hp));
        return WriteReply(std::format("ok: set_hp slot={} hp={}", *slot_opt, chr.hp), out_reply, capacity, out_size);
    }

    if (verb == "reload_mods") {
        if (m_callbacks.reload_mods == nullptr) {
            return WriteReply("err: reload_mods unavailable", out_reply, capacity, out_size);
        }
        const bool ok = m_callbacks.reload_mods(m_callbacks.user_data);
        return WriteReply(ok ? "ok: mods reloaded" : "err: mod reload failed", out_reply, capacity, out_size);
    }

    if (verb == "vanilla") {
        bool flag = false;
        if (!ParseBool(NextToken(rest), flag)) {
            return WriteReply("err: usage vanilla <on|off>", out_reply, capacity, out_size);
        }
        if (m_callbacks.set_vanilla != nullptr) {
            m_callbacks.set_vanilla(m_callbacks.user_data, flag);
        } else {
            HookSystem::SetVanillaMode(flag);
        }
        return WriteReply(std::format("ok: vanilla={}", flag ? "on" : "off"), out_reply, capacity, out_size);
    }

    if (verb == "lang") {
        const StrView tag = NextToken(rest);
        if (tag.empty() || m_callbacks.set_lang == nullptr) {
            return WriteReply("err: usage lang <bcp47>", out_reply, capacity, out_size);
        }
        const bool ok = m_callbacks.set_lang(m_callbacks.user_data, tag);
        return WriteReply(ok ? std::format("ok: lang={}", tag) : "err: invalid locale", out_reply, capacity, out_size);
    }

    return WriteReply(std::format("err: unknown command '{}'", verb), out_reply, capacity, out_size);
}

} // namespace bof3::bridge
