#include "games/bof3/bridge/host/dev_bridge.hpp"

#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/state/native_runtime.hpp"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <format>

extern "C" {
#include "battle/records.h"
#include "engine/party/item/item.h"
#include "game/character.h"
#include "game/game.h"
#include "game/state.h"
#include "slus/data.h"
}

namespace bof3::bridge {
namespace {

using ::core::f32;
using ::core::i32;
using ::core::u16;
using ::core::u32;
using ::core::u8;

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

[[nodiscard]] ::core::Opt<f32> ParseF32(StrView tok) noexcept {
    if (tok.empty()) return {};
    f32 val = 0.0f;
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

[[nodiscard]] ::core::Opt<u8> ParseOcclusionMode(StrView tok) noexcept {
    if (const auto n = ParseU32(tok); n.has_value() && *n <= 7u) return static_cast<u8>(*n);
    if (tok == "off") return u8{0u};
    if (tok == "backlit" || tok == "rim" || tok == "backlit_rim") return u8{1u};
    if (tok == "dither" || tok == "stipple" || tok == "dithered_stipple") return u8{2u};
    if (tok == "cutaway" || tok == "soft_cutaway") return u8{3u};
    if (tok == "glass" || tok == "fresnel" || tok == "fresnel_glass") return u8{4u};
    if (tok == "crystal" || tok == "crystal_echo") return u8{5u};
    if (tok == "ink" || tok == "silhouette" || tok == "ink_silhouette") return u8{6u};
    if (tok == "contour") return u8{7u};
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

[[nodiscard]] ::core::Opt<i32> ParseCasterId(StrView tok) noexcept {
    if (tok == "ryu") return CHAR_ID_RYU_YOUNG;
    if (tok == "ryu_adult" || tok == "adult_ryu") return CHAR_ID_RYU_ADULT;
    if (tok == "nina") return CHAR_ID_NINA_YOUNG;
    if (tok == "nina_adult" || tok == "adult_nina") return CHAR_ID_NINA_ADULT;
    if (tok == "garr") return CHAR_ID_GARR;
    if (tok == "teepo") return CHAR_ID_TEEPO;
    if (tok == "rei") return CHAR_ID_REI;
    if (tok == "momo") return CHAR_ID_MOMO;
    if (tok == "peco") return CHAR_ID_PECO;
    if (tok == "whelp") return CHAR_ID_WHELP;
    return {};
}

} // namespace

void DevBridge::NotifyVisualDiag() noexcept {
    if (m_callbacks.set_visual_diag != nullptr) {
        m_callbacks.set_visual_diag(m_callbacks.user_data, m_diag);
    }
}

bool DevBridge::Execute(StrView command_line, char* out_reply, usize capacity, usize* out_size) {
    StrView rest = command_line;
    const StrView verb = NextToken(rest);
    if (verb.empty()) return WriteReply("err: empty command", out_reply, capacity, out_size);

    if (verb == "help") {
        return WriteReply("commands: help status warp <area> [x z] scene <area> enter_battle <enc_id> "
                          "boss <0..34> spell_sandbox [caster] <spell> [enc] give_item <cat> <id> [qty] "
                          "set_hp <slot> <hp> reload_mods vanilla <on|off> ab_toggle "
                          "diag [status|reset|<flag> <on|off>] occlusion <0..7|name> [strength] [softness] "
                          "wind <on|off|reduced> lang <bcp47>",
                          out_reply, capacity, out_size);
    }

    if (verb == "status") {
        const WorldState w = ReadWorldState();
        return WriteReply(std::format("mode={} area={} frame={} scene={} step={} party={} enemies={} zenny={} "
                                      "vanilla={} occ={} occ_str={:.2f} occ_soft={:.2f} wind={}",
                                      w.game_mode, w.area_id, w.frame_count, w.scenario_id, w.scenario_step,
                                      w.party_count, w.enemy_count, w.zenny, HookSystem::IsVanillaMode() ? 1 : 0,
                                      m_diag.occlusion_mode, m_diag.occlusion_strength, m_diag.occlusion_softness,
                                      WindModeName(m_diag.wind_mode)),
                          out_reply, capacity, out_size);
    }

    if (verb == "warp" || verb == "scene") {
        if (!m_transitions.CanAcceptFieldWarp()) {
            return WriteReply("err: scene/warp requires active field gameplay", out_reply, capacity, out_size);
        }
        const auto area_opt = ParseU32(NextToken(rest));
        if (!area_opt || *area_opt >= kMaxAreaCount) {
            return WriteReply(verb == "scene" ? "err: usage scene <area 0..199>"
                                              : "err: usage warp <area 0..199> [x z]",
                              out_reply, capacity, out_size);
        }
        const i32 px = (verb == "warp") ? ParseI32(NextToken(rest)).value_or(-1) : -1;
        const i32 pz = (verb == "warp") ? ParseI32(NextToken(rest)).value_or(-1) : -1;
        if (!m_transitions.RequestWarp(*area_opt, px, pz)) {
            return WriteReply("err: warp rejected", out_reply, capacity, out_size);
        }
        return WriteReply(std::format("ok: {} area={}", verb, *area_opt), out_reply, capacity, out_size);
    }

    if (verb == "enter_battle") {
        if (!m_transitions.CanAcceptFieldWarp()) {
            return WriteReply("err: enter_battle requires active field gameplay", out_reply, capacity, out_size);
        }
        const auto enc_opt = ParseU32(NextToken(rest));
        if (!enc_opt || *enc_opt == 0u || *enc_opt >= BATTLE_ENC_COUNT) {
            return WriteReply("err: usage enter_battle <enc_id>", out_reply, capacity, out_size);
        }
        if (!m_transitions.RequestEncounter(*enc_opt)) {
            return WriteReply("err: enter_battle rejected", out_reply, capacity, out_size);
        }
        return WriteReply(std::format("ok: enter_battle enc={}", *enc_opt), out_reply, capacity, out_size);
    }

    if (verb == "boss") {
        const auto boss_opt = ParseU32(NextToken(rest));
        if (!boss_opt || *boss_opt >= kAuthenticBossCount) {
            return WriteReply("err: usage boss <0..34>", out_reply, capacity, out_size);
        }
        if (!m_transitions.CanAcceptSandboxTransition()) {
            return WriteReply("err: boss requires active field or battle gameplay", out_reply, capacity, out_size);
        }
        u32 enc = 0u;
        u32 area = 0u;
        if (!m_transitions.RequestBoss(*boss_opt, enc, area)) {
            return WriteReply("err: boss transition rejected", out_reply, capacity, out_size);
        }
        return WriteReply(area != 0u ? std::format("ok: boss={} enc={} area={}", *boss_opt, enc, area)
                                     : std::format("ok: boss={} enc={}", *boss_opt, enc),
                          out_reply, capacity, out_size);
    }

    if (verb == "spell_sandbox") {
        if (!m_transitions.CanAcceptSandboxTransition()) {
            return WriteReply("err: spell_sandbox requires active field or battle gameplay", out_reply, capacity,
                              out_size);
        }
        const StrView first = NextToken(rest);
        const StrView second = NextToken(rest);
        i32 caster_id = -1;
        ::core::Opt<u32> spell_opt{};
        u32 enc = 36u;
        if (const auto named_caster = ParseCasterId(first); named_caster.has_value()) {
            caster_id = *named_caster;
            spell_opt = ParseU32(second);
            enc = ParseU32(NextToken(rest)).value_or(36u);
        } else {
            const StrView third = NextToken(rest);
            if (!third.empty()) {
                const auto num_caster = ParseU32(first);
                if (num_caster.has_value() && *num_caster <= CHAR_ID_WHELP) {
                    caster_id = static_cast<i32>(*num_caster);
                    spell_opt = ParseU32(second);
                    enc = ParseU32(third).value_or(36u);
                }
            } else {
                spell_opt = ParseU32(first);
                enc = ParseU32(second).value_or(36u);
            }
        }
        if (!spell_opt || *spell_opt == 0u || enc == 0u || enc >= BATTLE_ENC_COUNT) {
            return WriteReply("err: usage spell_sandbox [caster] <spell_id> [enc_id]", out_reply, capacity, out_size);
        }
        u32 area = 0u;
        if (!m_transitions.RequestSpellSandbox(caster_id, *spell_opt, enc, area)) {
            return WriteReply("err: spell_sandbox rejected", out_reply, capacity, out_size);
        }
        return WriteReply(
            area != 0u
                ? std::format("ok: spell_sandbox caster={} spell={} enc={} area={}", caster_id, *spell_opt, enc, area)
                : std::format("ok: spell_sandbox caster={} spell={} enc={}", caster_id, *spell_opt, enc),
            out_reply, capacity, out_size);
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

    if (verb == "vanilla" || verb == "ab_toggle") {
        bool flag = !m_diag.vanilla;
        if (verb == "vanilla" && !ParseBool(NextToken(rest), flag)) {
            return WriteReply("err: usage vanilla <on|off>", out_reply, capacity, out_size);
        }
        m_diag.vanilla = flag;
        if (m_callbacks.set_vanilla != nullptr) {
            m_callbacks.set_vanilla(m_callbacks.user_data, flag);
        } else {
            HookSystem::SetVanillaMode(flag);
        }
        NotifyVisualDiag();
        return WriteReply(verb == "ab_toggle" ? std::format("ok: ab_toggle mode={}", flag ? "vanilla" : "enhanced")
                                              : std::format("ok: vanilla={}", flag ? "on" : "off"),
                          out_reply, capacity, out_size);
    }

    if (verb == "occlusion") {
        const auto mode_opt = ParseOcclusionMode(NextToken(rest));
        if (!mode_opt) {
            return WriteReply("err: usage occlusion <0..7|off|rim|stipple|cutaway|glass|crystal|ink|contour> "
                              "[strength 0..1] [softness 0..1]",
                              out_reply, capacity, out_size);
        }
        m_diag.occlusion_mode = *mode_opt;
        if (const auto strength_opt = ParseF32(NextToken(rest)); strength_opt.has_value()) {
            m_diag.occlusion_strength = std::clamp(*strength_opt, 0.0f, 1.0f);
        }
        if (const auto soft_opt = ParseF32(NextToken(rest)); soft_opt.has_value()) {
            m_diag.occlusion_softness = std::clamp(*soft_opt, 0.0f, 1.0f);
        }
        NotifyVisualDiag();
        return WriteReply(std::format("ok: occlusion mode={} strength={:.2f} softness={:.2f}", m_diag.occlusion_mode,
                                      m_diag.occlusion_strength, m_diag.occlusion_softness),
                          out_reply, capacity, out_size);
    }

    if (verb == "wind") {
        const auto mode_opt = ParseWindMode(NextToken(rest));
        if (!mode_opt) {
            return WriteReply("err: usage wind <on|off|reduced>", out_reply, capacity, out_size);
        }
        m_diag.wind_mode = *mode_opt;
        NotifyVisualDiag();
        return WriteReply(std::format("ok: wind={}", WindModeName(m_diag.wind_mode)), out_reply, capacity, out_size);
    }

    if (verb == "diag") {
        const StrView key = NextToken(rest);
        if (key.empty() || key == "status") {
            return WriteReply(std::format("ok: diag vanilla={} shadows={} ao={} reflections={} lighting={} "
                                          "extensions={} normals={} depth={} debug_ao={} debug_shadow={} occ={} "
                                          "wind={}",
                                          m_diag.vanilla ? 1 : 0, m_diag.shadows_enabled ? 1 : 0,
                                          m_diag.ao_enabled ? 1 : 0, m_diag.reflections_enabled ? 1 : 0,
                                          m_diag.lighting_enabled ? 1 : 0, m_diag.sprite_extensions_enabled ? 1 : 0,
                                          m_diag.debug_normals ? 1 : 0, m_diag.debug_depth ? 1 : 0,
                                          m_diag.debug_ao ? 1 : 0, m_diag.debug_shadow ? 1 : 0, m_diag.occlusion_mode,
                                          WindModeName(m_diag.wind_mode)),
                              out_reply, capacity, out_size);
        }
        if (key == "reset") {
            const bool keep_vanilla = m_diag.vanilla;
            m_diag = {};
            m_diag.vanilla = keep_vanilla;
            NotifyVisualDiag();
            return WriteReply("ok: diag reset", out_reply, capacity, out_size);
        }
        bool flag = false;
        if (!ParseBool(NextToken(rest), flag)) {
            return WriteReply("err: usage diag <status|reset|shadows|ao|reflections|lighting|extensions|"
                              "normals|depth|debug_ao|debug_shadow> [on|off]",
                              out_reply, capacity, out_size);
        }
        if (key == "shadows") {
            m_diag.shadows_enabled = flag;
        } else if (key == "ao") {
            m_diag.ao_enabled = flag;
        } else if (key == "reflections") {
            m_diag.reflections_enabled = flag;
        } else if (key == "lighting") {
            m_diag.lighting_enabled = flag;
        } else if (key == "extensions") {
            m_diag.sprite_extensions_enabled = flag;
        } else if (key == "normals") {
            m_diag.debug_normals = flag;
        } else if (key == "depth") {
            m_diag.debug_depth = flag;
        } else if (key == "debug_ao") {
            m_diag.debug_ao = flag;
        } else if (key == "debug_shadow") {
            m_diag.debug_shadow = flag;
        } else {
            return WriteReply(std::format("err: unknown diag key '{}'", key), out_reply, capacity, out_size);
        }
        NotifyVisualDiag();
        return WriteReply(std::format("ok: diag {}={}", key, flag ? "on" : "off"), out_reply, capacity, out_size);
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
