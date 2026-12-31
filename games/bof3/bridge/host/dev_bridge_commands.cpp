#include "dev_bridge_internal.hpp"
#include "games/bof3/bridge/host/dev_bridge.hpp"
#include "games/bof3/bridge/host/port.h"

#include <algorithm>
#include <array>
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
    u32 encounter_id = 36u;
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
        out.encounter_id = dev_parse::ParseU32(dev_parse::NextToken(rest)).value_or(36u);
    } else if (const StrView third = dev_parse::NextToken(rest); !third.empty()) {
        if (const auto num_caster = dev_parse::ParseU32(first);
            num_caster.has_value() && *num_caster <= CHAR_ID_WHELP) {
            out.caster_id = static_cast<i32>(*num_caster);
            spell_opt = dev_parse::ParseU32(second);
            out.encounter_id = dev_parse::ParseU32(third).value_or(36u);
        }
    } else {
        spell_opt = dev_parse::ParseU32(first);
        out.encounter_id = dev_parse::ParseU32(second).value_or(36u);
    }
    if (spell_opt.has_value() && *spell_opt != 0u && out.encounter_id != 0u && out.encounter_id < BATTLE_ENC_COUNT) {
        out.spell_id = *spell_opt;
        out.valid = true;
    }
    return out;
}

} // namespace

::core::Opt<bool> DevBridge::HandleSceneCommands(StrView verb, StrView rest, const DevReplySink& reply) {
    if (verb != "warp" && verb != "scene") return {};
    if (!m_transitions.CanAcceptFieldWarp()) {
        return reply.Write("err: scene/warp requires active field gameplay");
    }
    const auto area_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
    if (!area_opt || *area_opt >= kMaxAreaCount) {
        return reply.Write(verb == "scene" ? "err: usage scene <area 0..199>" : "err: usage warp <area 0..199> [x z]");
    }
    const i32 px = (verb == "warp") ? dev_parse::ParseI32(dev_parse::NextToken(rest)).value_or(-1) : -1;
    const i32 pz = (verb == "warp") ? dev_parse::ParseI32(dev_parse::NextToken(rest)).value_or(-1) : -1;
    if (!m_transitions.RequestWarp(*area_opt, px, pz)) {
        return reply.Write("err: warp rejected");
    }
    return reply.Write(std::format("ok: {} area={}", verb, *area_opt));
}

::core::Opt<bool> DevBridge::HandleBattleAndBossCommands(StrView verb, StrView rest, const DevReplySink& reply) {
    if (verb == "enter_battle") {
        if (!m_transitions.CanAcceptFieldWarp()) {
            return reply.Write("err: enter_battle requires active field gameplay");
        }
        const auto enc_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
        if (!enc_opt || *enc_opt == 0u || *enc_opt >= BATTLE_ENC_COUNT) {
            return reply.Write("err: usage enter_battle <enc_id>");
        }
        if (!m_transitions.RequestEncounter(*enc_opt)) return reply.Write("err: enter_battle rejected");
        return reply.Write(std::format("ok: enter_battle enc={}", *enc_opt));
    }

    if (verb == "boss") {
        const auto boss_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
        if (!boss_opt || *boss_opt >= kAuthenticBossCount) return reply.Write("err: usage boss <0..34>");
        if (!m_transitions.CanAcceptSandboxTransition()) {
            return reply.Write("err: boss requires active field or battle gameplay");
        }
        u32 enc = 0u;
        u32 area = 0u;
        if (!m_transitions.RequestBoss(*boss_opt, enc, area)) return reply.Write("err: boss transition rejected");
        return reply.Write(area != 0u ? std::format("ok: boss={} enc={} area={}", *boss_opt, enc, area)
                                      : std::format("ok: boss={} enc={}", *boss_opt, enc));
    }

    if (verb == "spell_sandbox") {
        if (!m_transitions.CanAcceptSandboxTransition()) {
            return reply.Write("err: spell_sandbox requires active field or battle gameplay");
        }
        const SpellSandboxArgs args = ParseSpellSandboxArgs(rest);
        if (!args.valid) return reply.Write("err: usage spell_sandbox [caster] <spell_id> [enc_id]");
        u32 area = 0u;
        if (!m_transitions.RequestSpellSandbox(args.caster_id, args.spell_id, args.encounter_id, area)) {
            return reply.Write("err: spell_sandbox rejected");
        }
        return reply.Write(area != 0u ? std::format("ok: spell_sandbox caster={} spell={} enc={} area={}",
                                                    args.caster_id, args.spell_id, args.encounter_id, area)
                                      : std::format("ok: spell_sandbox caster={} spell={} enc={}", args.caster_id,
                                                    args.spell_id, args.encounter_id));
    }
    return {};
}

::core::Opt<bool> DevBridge::HandlePartyAndSaveCommands(StrView verb, StrView rest, const DevReplySink& reply) {
    if (verb == "give_item") {
        const auto cat_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
        const auto id_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
        const u32 qty = std::clamp<u32>(dev_parse::ParseU32(dev_parse::NextToken(rest)).value_or(1u), 1u, 99u);
        if (!cat_opt || !id_opt) return reply.Write("err: usage give_item <category> <item_id> [qty]");
        const int added = Item_Add(static_cast<u8>(*cat_opt), static_cast<u8>(*id_opt), static_cast<u8>(qty), 0);
        return reply.Write(added != 0 ? std::format("ok: give_item cat={} id={} qty={}", *cat_opt, *id_opt, qty)
                                      : "err: full");
    }

    if (verb == "set_hp") {
        const auto slot_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
        const auto hp_opt = dev_parse::ParseU32(dev_parse::NextToken(rest));
        if (!slot_opt || !hp_opt || *slot_opt >= PARTY_SLOT_COUNT) {
            return reply.Write("err: usage set_hp <slot 0..2> <hp>");
        }
        auto& chr = g_Game.members[*slot_opt].chr;
        const u16 max_hp = std::max<u16>(chr.stats.max_hp, 1u);
        chr.hp = static_cast<u16>(std::min<u32>(*hp_opt, max_hp));
        return reply.Write(std::format("ok: set_hp slot={} hp={}", *slot_opt, chr.hp));
    }
    return {};
}

} // namespace bof3::bridge
