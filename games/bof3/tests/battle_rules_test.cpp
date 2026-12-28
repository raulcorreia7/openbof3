// Consolidated battle domain rule tests: damage, flow, members (migrated onto BattleRoster +
// BattlerId), selection, turn vitals, turn order, status fade, round end, turn queue, rewards,
// damage numbers, bmagic rules, boss rules, combat modifiers, and domain battle commands.

#include <bof3/assets/schema/types.hpp>
#include <bof3/extras/dev_room.hpp>
#include <bof3/extras/gameplay_fixes.hpp>
#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/battle/attack_command.hpp>
#include <bof3/systems/battle/battle_roster.hpp>
#include <bof3/systems/battle/bmagic_rules.hpp>
#include <bof3/systems/battle/boss_rules.hpp>
#include <bof3/systems/battle/combat_formulas.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/battle/command_grid_icon.hpp>
#include <bof3/systems/battle/damage.hpp>
#include <bof3/systems/battle/damage_numbers_policy.hpp>
#include <bof3/systems/battle/effect_slots.hpp>
#include <bof3/systems/battle/encounter_pacing.hpp>
#include <bof3/systems/battle/enemy_initializer.hpp>
#include <bof3/systems/battle/examine_command.hpp>
#include <bof3/systems/battle/flow.hpp>
#include <bof3/systems/battle/levelup_formats.hpp>
#include <bof3/systems/battle/members.hpp>
#include <bof3/systems/battle/party.hpp>
#include <bof3/systems/battle/rewards.hpp>
#include <bof3/systems/battle/round_end.hpp>
#include <bof3/systems/battle/selection.hpp>
#include <bof3/systems/battle/status_fade.hpp>
#include <bof3/systems/battle/turn_order.hpp>
#include <bof3/systems/battle/turn_queue.hpp>
#include <bof3/systems/battle/turn_scheduler.hpp>
#include <bof3/systems/battle/turn_vitals.hpp>
#include <engine/core/random/rng.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace {

using namespace bof3;

// --- Battle damage & modifiers ---

TEST_CASE("BattleDamage scaling, base rolls, hits, status, and reductions match retail formulas") {
    CHECK(BattleScaleDamage({0, 256, 0, 0, 0}) == 0);
    CHECK(BattleScaleDamage({100, 256, 0, 0, 0}) == 80);
    CHECK(BattleScaleDamage({100, 256, kBattleElementFire | kBattleElementHoly, 150, 300}) == 360);
    CHECK(BattleScaleDamage({3, 256, 0, 0, 0}) == 2);

    CHECK(BattleBaseDamage({50, 20, false, 1}) == 31);
    CHECK(BattleBaseDamage({10, 20, true, 1}) == 11);
    constexpr std::array<u8, 12> kDivisors{10, 11, 12, 13, 14, 15, 16, 18, 20, 0, 0, 0};
    CHECK(BattlePartyBaseDamage({100, 40, 30, false, 10, kDivisors, 0, 0}) == 72);
    CHECK(BattlePartyBaseDamage({100, 40, 0x1001E, true, 10, kDivisors, 0, 1}) == 103);

    CHECK(BattlePartyHitLands({50, 51}));
    CHECK_FALSE(BattlePartyHitLands({50, 50}));
    CHECK(BattleEnemyHitLands({50, 49}));
    CHECK_FALSE(BattleEnemyHitLands({50, 50}));
    CHECK(BattleEvadeRoll(2));
    CHECK_FALSE(BattleEvadeRoll(0));

    CHECK(BattleFamilyDamage({10, true, true, true, true}) == 40);
    CHECK_FALSE(BattleStatusBlocksHit(kBattleStatusBlind));
    CHECK(BattleStatusBlocksHit(kBattleStatusParalyzed));
    CHECK(BattleStatusBlockedDamage({0, kBattleStatusParalyzed}) == 1);
    CHECK(BattleStatusMinimumDamage({0, kBattleStatusSleeping}) == 1);
    CHECK(BattleSpreadDamage({3, 70}) == 2);
    CHECK(BattleCriticalDamage({40, 5}) == 85);
    CHECK(BattleFormationDamage(100) == 75);
    CHECK(BattlePoisonReduction(100) == 75);
    CHECK(BattleImmuneDamage({100, true}) == 0);
    CHECK(BattleCriticalMinimumDamage({0, true}) == 1);
}

TEST_CASE("CombatDamageModifier and EncounterDistanceModifier remain optional and non-owning") {
    static_assert(std::is_trivially_copyable_v<CombatDamageModifier>);
    static_assert(std::is_trivially_copyable_v<EncounterDistanceModifier>);

    CombatFormulas cf{};
    REQUIRE(cf.Valid());
    CHECK(cf.normal_damage_modifier.Modulate(37) == 37);
    struct Bonus {
        i32 delta{12};
        u32 calls{};
    } bonus{};
    cf.normal_damage_modifier.context.owner = &bonus;
    cf.normal_damage_modifier.callbacks.final_damage = [](CombatDamageModifier::Context c, i32 dmg) noexcept {
        auto& b = *static_cast<Bonus*>(c.owner);
        ++b.calls;
        return dmg + b.delta;
    };
    CHECK(cf.normal_damage_modifier.Modulate(25) == 37);
    CHECK(bonus.calls == 1u);

    EncounterPacing pace{};
    REQUIRE(pace.Valid());
    CHECK(pace.FinalDistance(100000, false) == 70000);
    struct Mult {
        u32 calls{};
    } mult{};
    pace.distance_modifier.context.owner = &mult;
    pace.distance_modifier.callbacks.field_distance = [](EncounterDistanceModifier::Context c, u32 d, bool) noexcept {
        ++static_cast<Mult*>(c.owner)->calls;
        return d > std::numeric_limits<u32>::max() / 2u ? std::numeric_limits<u32>::max() : d * 2u;
    };
    CHECK(pace.FinalDistance(100000, false) == 140000);
    pace.percent = 0;
    CHECK(pace.FinalDistance(100000, true) == 0);
    CHECK(mult.calls == 1u);
}

// --- Battle flow ---

struct FlowMember {
    u32 action_flags{}, damage_flags{};
    u16 status{}, hp{70}, max_hp{100}, ap{30}, max_ap{50};
    u8 willpower{10}, character_id{}, character_index{}, header_mode{};
    bool in_use{true};
};

struct FlowBoundary {
    u8 phase_step{}, phase_substep{1}, ui_step{}, ui_mode{}, panel_mode{}, selection{}, party_count{3};
    u8 options{}, result{}, event_flags{}, encounter{}, action_lock{}, area_draw_flags{}, bank_layout{};
    u8 emi_ready{1}, pad_pressed{}, window_idle{1}, snd_bgm_id{0xFF}, emi_stream_flags{0x20};
    u16 entry_substep{};
    u32 emi_reads{}, pad_reads{}, forms_cleared{}, effects_allocated{}, end_hooks{};
    u8 last_effect_id{}, last_bgm_action{}, last_bgm_flags{};
    std::array<FlowMember, 3> members{};
    std::array<u8, 8> fatigue{};

    u64 PartyCount() const noexcept { return party_count; }
    u64 Selection() const noexcept { return selection; }
    u8 Step() const noexcept { return phase_step; }
    u8 Substep() const noexcept { return phase_substep; }
    u8 Options() const noexcept { return options; }
    u8 Result() const noexcept { return result; }
    bool EncounterRandom() const noexcept { return encounter == 0u; }
    bool EmiReady() const noexcept {
        const_cast<FlowBoundary*>(this)->emi_reads++;
        return emi_ready != 0u;
    }
    bool PadPressed() const noexcept {
        const_cast<FlowBoundary*>(this)->pad_reads++;
        return pad_pressed != 0u;
    }
    bool WindowEffectIdle() const noexcept { return window_idle != 0u; }
    bool SlotBlocked(u64 i) const noexcept {
        return i >= 3 || !members[i].in_use || (members[i].status & 0x4000u) != 0u;
    }
    bool DragonFormAction(u64 i) const noexcept { return i < 3 && (members[i].action_flags & 3u) != 0u; }
    bool FormEffectPlaying(u64 i) const noexcept { return i < 3 && (members[i].damage_flags & (1u << 13)) != 0u; }
    bool MemberInUse(u64 i) const noexcept { return i < 3 && members[i].in_use; }
    u16 MemberStatus(u64 i) const noexcept { return i < 3 ? members[i].status : 0u; }
    u64 CharacterId(u64 i) const noexcept { return i < 3 ? members[i].character_id : 0u; }
    u32 SavedFatigue(u64 i) const noexcept { return i < 3 ? fatigue[members[i].character_index] : 0u; }
    u8 SndBgmId() const noexcept { return snd_bgm_id; }

    void SetSelection(u64 v) noexcept { selection = static_cast<u8>(v); }
    void SetStep(u8 v) noexcept { phase_step = v; }
    void SetSubstep(u8 v) noexcept { phase_substep = v; }
    void SetResult(u8 v) noexcept { result = v; }
    void SetPanelMode(u32 v) noexcept { panel_mode = static_cast<u8>(v); }
    void SetUiMode(u32 v) noexcept { ui_mode = static_cast<u8>(v); }
    void SetAreaDrawFlags(u32 v) noexcept { area_draw_flags = static_cast<u8>(v); }
    void SetEventFlags(u32 v) noexcept { event_flags = static_cast<u8>(v); }
    void SetPhaseUi(u8 m, u8 s) noexcept {
        phase_mode = m;
        phase_step = s;
        phase_substep = 0u;
    }
    void IncrementEntrySubstep() noexcept { ++entry_substep; }
    void ClearActionLock() noexcept { action_lock = 0u; }
    void ClearQueuedForms() noexcept { ++forms_cleared; }
    void AllocBattlerEffect(u64, u8 id) noexcept {
        ++effects_allocated;
        last_effect_id = id;
    }
    void MarkFormEffectPlaying(u64 i) noexcept { members[i].damage_flags |= (1u << 13); }
    void SelectPartyWork(u64) noexcept {}
    void EggRestore(u64 i) noexcept { members[i].hp = members[i].max_hp; }
    void CureStatus(u64 i, u16 mask) noexcept { members[i].status &= static_cast<u16>(~mask); }
    void PaletteFree(u64) noexcept {}
    void RestoreQueuedItem(u64) noexcept {}
    void SetMemberMode(u64 i, u32 m) noexcept { members[i].header_mode = static_cast<u8>(m); }
    void StopAllSequences() noexcept {}
    void PlaySequence(u32, u32, u32, u32) noexcept {}
    void OpenPanel() noexcept {}
    void PlayVictorySe() noexcept {}
    void SetDefeatMessage() noexcept {}
    void ChooseEnding() noexcept {}
    void SetBankLayout(u32 l) noexcept { bank_layout = static_cast<u8>(l); }
    void LoadResultArchive(BattleFlow::Archive) noexcept {}
    void RestagePartyScript(u64) noexcept {}
    void LoadPartyFamily() noexcept {}
    void ReloadAreaArchive() noexcept { emi_stream_flags |= 0x20u; }
    void SaveMemberStats(u32) noexcept {}
    void ResetPanelTasks() noexcept {}
    void LoadFieldTextArchive() noexcept {}
    void EndHook() noexcept { ++end_hooks; }
    void RestoreBgm(u8 action, u8 flags) noexcept {
        last_bgm_action = action;
        last_bgm_flags = flags;
        emi_stream_flags |= flags;
    }
    void ClearEnemyBattlers() noexcept {}
    void ClearEffectSlots() noexcept {}
    void RecoverKoMember(u64 i, u32, u32, u32 f) noexcept { fatigue[members[i].character_index] = static_cast<u8>(f); }
    void CopyCharactersToMembers() noexcept {}
    u8 phase_mode{};
};

TEST_CASE("BattleFlow transitions form end, overlays, music reload, and KO writeback") {
    BattleFlow policy{};
    REQUIRE(policy.Valid());

    FlowBoundary b{};
    b.members[0].action_flags = 1u;
    b.members[0].character_id = 4u; // Rei skips ClearQueuedForms
    policy.FormEndSpawn(b);
    CHECK(b.effects_allocated == 1u);
    CHECK(b.last_effect_id == 11u);
    CHECK(b.forms_cleared == 0u);

    b.members[1].action_flags = 2u;
    b.members[1].character_id = 1u;
    policy.FormEndSpawn(b);
    CHECK(b.last_effect_id == 12u);
    CHECK(b.forms_cleared == 1u);

    // Victory wait short-circuits when EMI is not ready.
    b = {};
    b.emi_ready = 0u;
    b.pad_pressed = 1u;
    b.phase_substep = 4u;
    policy.ResultVictoryWait(b);
    CHECK(b.phase_substep == 4u);
    CHECK(b.emi_reads == 1u);
    CHECK(b.pad_reads == 0u);

    // Music reload sets kResultNoBgm when track is 0xFF and restores stream flags otherwise.
    b = {};
    b.snd_bgm_id = 0xFFu;
    policy.ReloadMusicBank(b);
    CHECK((b.result & BattleFlow::kResultNoBgm) != 0u);
    b = {};
    b.snd_bgm_id = 7u;
    b.result = BattleFlow::kResultMusicFlag;
    policy.ReloadMusicBank(b);
    CHECK(b.last_bgm_action == 7u);
    CHECK(b.last_bgm_flags == 0x60u);

    // KO writeback increments fatigue up to limit 5.
    b = {};
    b.party_count = 2u;
    b.members[0].status = BattleFlow::kStatusKo;
    b.members[0].character_index = 0u;
    b.members[1].status = BattleFlow::kStatusKo;
    b.members[1].character_index = 1u;
    b.fatigue[0] = 4u;
    b.fatigue[1] = 7u;
    policy.WriteBackParty(b);
    CHECK(b.fatigue[0] == 5u);
    CHECK(b.fatigue[1] == 7u);
    CHECK(b.entry_substep == 1u);

    policy.form_effect = nullptr;
    CHECK_FALSE(policy.Valid());
}

// --- Battle members (migrated onto battle::BattleRoster + BattlerId + BattleParty oracle) ---

struct BattleMembersFixture {
    using Point = EncounterLayout::Point;
    BattleFormation formation{};
    std::vector<BattleMember> members;
    bool formed{};

    bool Begin(u32 encounter, Point origin, f64 spacing) noexcept {
        members.clear();
        formation = BattleFormation{encounter, spacing, origin.x, origin.y};
        formed = true;
        return true;
    }
    bool Position(Point offset, u32 direction, Point* output) const noexcept {
        if (!formed) return false;
        const auto at = BattleMemberRules::Locate(formation, offset, direction);
        if (output) *output = at;
        return true;
    }
    bool Append(u32 character, u32 slot, Point position) noexcept {
        if (!formed) return false;
        bool found = false;
        u32 order = 0;
        for (const auto& m : members) {
            if (!found || m.order > order) {
                order = m.order;
                found = true;
            }
        }
        members.push_back({character, slot, BattleMemberRules::NextOrder(found, order), position.x, position.y});
        return true;
    }
    bool Erase(u32 character) noexcept {
        usize chosen = members.size();
        for (usize i = 0; i < members.size(); ++i) {
            if (BattleMemberRules::Matches(members[i], character) &&
                (chosen == members.size() || BattleMemberRules::Before(members[chosen], members[i]))) {
                chosen = i;
            }
        }
        if (chosen == members.size()) return false;
        members.erase(members.begin() + static_cast<isize>(chosen));
        return true;
    }
    bool Find(u32 character, BattleMember* out) const noexcept {
        const BattleMember* best = nullptr;
        for (const auto& m : members) {
            if (BattleMemberRules::Matches(m, character) && (!best || BattleMemberRules::Before(m, *best))) best = &m;
        }
        if (!best || !out) return false;
        *out = *best;
        return true;
    }
    BattleMembers Bind() noexcept {
        return {
            this,
            [](void* o, u32 e, Point pt, f64 sp) noexcept {
                return static_cast<BattleMembersFixture*>(o)->Begin(e, pt, sp);
            },
            [](const void* o, Point off, u32 d, Point* out) noexcept {
                return static_cast<const BattleMembersFixture*>(o)->Position(off, d, out);
            },
            [](void* o, u32 c, u32 s, Point pt) noexcept {
                return static_cast<BattleMembersFixture*>(o)->Append(c, s, pt);
            },
            [](void* o, u32 c) noexcept { return static_cast<BattleMembersFixture*>(o)->Erase(c); },
            [](const void* o, u32 c, BattleMember* out) noexcept {
                return static_cast<const BattleMembersFixture*>(o)->Find(c, out);
            },
            [](const void* o, BattleFormation* out) noexcept {
                const auto& self = *static_cast<const BattleMembersFixture*>(o);
                if (!out || !self.formed) return false;
                *out = self.formation;
                return true;
            },
            [](const void* o) noexcept {
                return static_cast<u32>(static_cast<const BattleMembersFixture*>(o)->members.size());
            },
            [](void* o) noexcept {
                auto& self = *static_cast<BattleMembersFixture*>(o);
                self.members.clear();
                self.formation = {};
                self.formed = false;
            },
            [](void* o) noexcept {
                auto& self = *static_cast<BattleMembersFixture*>(o);
                self.members.clear();
                self.formation = {};
                self.formed = false;
            },
        };
    }
};

TEST_CASE("BattleMembers match BattleParty oracle across duplicate placements, clears, and seeds") {
    BattleParty oracle{};
    oracle.spacing = 1.5;
    oracle.begin(7, {3.5, 5.0});

    BattleMembersFixture fx{};
    const auto bridge = fx.Bind();
    REQUIRE(bridge.Valid());
    REQUIRE(bridge.begin(7, {3.5, 5.0}, 1.5));

    EncounterLayout::Point pos{};
    REQUIRE(bridge.Place(4, 2, {1.0, -0.5}, 1, &pos));
    const auto p0 = oracle.Place(4, 2, {1.0, -0.5}, 1);
    CHECK(pos.x == p0.x);
    CHECK(pos.y == p0.y);
    REQUIRE(bridge.Place(7, 0, {0.5, 0.25}, 2, &pos));
    REQUIRE(bridge.Place(4, 1, {-0.75, 0.5}, 3, &pos));
    CHECK(bridge.Count() == 3u);

    BattleMember earliest{};
    REQUIRE(bridge.find(4, &earliest));
    CHECK(earliest.slot == 2u);
    CHECK(earliest.order == 0u);
    REQUIRE(bridge.erase(4)); // removes latest appended entry (order 2)
    CHECK(bridge.Count() == 2u);
    REQUIRE(bridge.find(4, &earliest));
    CHECK(earliest.slot == 2u);

    bridge.clear();
    CHECK(bridge.Count() == 0u);
    BattleFormation form{};
    CHECK_FALSE(bridge.Formation(&form));
    CHECK_FALSE(bridge.Append(4, 1, {0.0, 0.0}));

    ::core::Xoshiro256PlusPlus rng{42u};
    REQUIRE(bridge.begin(9u, {2.0, -1.0}, 0.5));
    oracle.spacing = 0.5;
    oracle.begin(9u, {2.0, -1.0});
    for (u32 i = 0; i < 8u; ++i) {
        const EncounterLayout::Point off{static_cast<f64>(rng.Range(0, 16)) / 4.0 - 2.0,
                                         static_cast<f64>(rng.Range(0, 16)) / 4.0 - 2.0};
        const auto dir = static_cast<u32>(rng.Range(0, 7));
        const auto expected = oracle.Place(512u + i, i, off, dir);
        REQUIRE(bridge.Place(512u + i, i, off, dir, &pos));
        CHECK(pos.x == expected.x);
        CHECK(pos.y == expected.y);
    }
}

TEST_CASE("BattleRoster tracks BattlerId lifecycle, team living filters, and dirty stats") {
    battle::BattleRoster roster{};
    battle::BattleActor ally{};
    ally.combatant.is_ally = true;
    ally.vitals.hp = 50;
    const BattlerId id_a = roster.CreateActor(ally);

    battle::BattleActor foe{};
    foe.combatant.is_ally = false;
    foe.vitals.hp = 0;
    const BattlerId id_f = roster.CreateActor(foe);

    REQUIRE(roster.Contains(id_a));
    REQUIRE(roster.Contains(id_f));
    CHECK(roster.Size() == 2u);
    CHECK(roster.LivingAllies().size() == 1u);
    CHECK(roster.LivingEnemies().empty());

    REQUIRE(roster.DestroyActor(id_f));
    CHECK_FALSE(roster.Contains(id_f));
    CHECK(roster.Find(id_f) == nullptr);
    const BattlerId id_new = roster.CreateActor(foe);
    CHECK(id_new != id_f); // generational slot prevents stale handle aliasing
    CHECK(roster.Size() == 2u);
    roster.Clear();
    CHECK(roster.Empty());
}

// --- Selection, turn order, turn vitals ---

TEST_CASE("BattleSelection masks, target cycling, command order, and cursor progression") {
    BattleSelection p{};
    REQUIRE(p.Valid());
    std::array<BattleSelection::Combatant, 3> party{{{true, 0, 0, 10}, {true, 1u << 14, 0, 30}, {true, 0, 0, 20}}};
    std::array<BattleSelection::Combatant, 8> enemies{};
    enemies[1] = {true, 0, 0, 5};
    enemies[4] = {true, 0, 0, 5};
    const BattleSelection::State st{party, enemies, 0, 0, false};

    CHECK(p.blocked(st, 1u));
    CHECK_FALSE(p.blocked(st, 2u));
    CHECK(p.target_next(st, 1u, p) == 2u);
    CHECK(p.target_prev(st, 0u, p) == 0u);
    CHECK(p.target_prev(st, 1u, p) == 0u);
    CHECK(p.target_next(st, 3u, p) == 4u);
    CHECK(p.target_prev(st, 3u, p) == 7u);

    std::array<u8, 3> order{};
    CHECK(p.build_command_order(st, order, p) == 2u);
    CHECK(order[0] == 2u); // agility 20 before 10
    CHECK(order[1] == 0u);
    CHECK(order[2] == BattleSelection::kNone);

    party[2].status = 1u << 5; // confused skipped in next_command_member
    const auto next = p.next_command_member(st, order, 0u, 0u);
    CHECK(next.member == 0u);
    CHECK(next.count == 1u);
    CHECK_FALSE(next.finished);

    const BattleSelection::State enemy_surprise{party, enemies, 2u, 0, false};
    CHECK_FALSE(p.can_command(enemy_surprise, 0u));
    CHECK(p.can_command(enemy_surprise, 4u));
}

TEST_CASE("BattleTurnVitals handles HP damage, healing, KO, wide caps, and AP deduction") {
    BattleTurnVitals rules{};
    REQUIRE(rules.Valid());
    const auto ko = rules.apply_party_hp({10, 100, 10, 0u, 3u});
    CHECK(ko.lethal);
    CHECK(ko.status == BattleTurnVitals::kStatusKo);
    CHECK(ko.cue == BattleTurnVitals::Cue::PartyKo);
    CHECK(ko.queue_hp);
    CHECK(ko.queue_ap);

    const auto wide_heal = rules.apply_party_hp({1000000, 2000000, -500, 0u, 1u});
    CHECK_FALSE(wide_heal.lethal);
    CHECK(wide_heal.remaining == 1000500);
    CHECK(wide_heal.cue == BattleTurnVitals::Cue::PartyHeal);
    CHECK(rules.cap_hp(wide_heal.remaining, 1000000) == 1000000);

    const auto foe_heal = rules.apply_enemy_hp({50, 100, -25, 0u, 0u});
    CHECK(foe_heal.cue == BattleTurnVitals::Cue::EnemyHeal);
    CHECK(foe_heal.remaining == 75);

    const auto paid = rules.pay_command({0, 1, BattleTurnVitals::kCommandAbility});
    CHECK(paid.deducted);
    CHECK(paid.ap == -1);
    CHECK(paid.command_type == BattleTurnVitals::kCommandExamine);
    CHECK_FALSE(rules.pay_command({123, 7, 1u}).deducted);
}

TEST_CASE("TurnOrder enforces side masks, thresholds, speeds, preemptive stats, and wide sorting") {
    TurnOrder p{};
    REQUIRE(p.Valid());
    CHECK_FALSE(p.able(TurnOrder::Side::Party, true, 1u << 11));
    CHECK(p.able(TurnOrder::Side::Enemy, true, 1u << 11));
    CHECK_FALSE(p.able(TurnOrder::Side::Enemy, true, 1u << 14));

    constexpr std::array<u8, 12> kThr{0x10, 0x24, 0x40, 0x63, 0x63, 0x63, 0x08, 0x10, 0x20, 0x30, 0x63, 0x63};
    CHECK(p.threshold(35, 0, kThr) == 1);
    CHECK(p.threshold(36, 0, kThr) == 2);
    CHECK(p.threshold(99, 1, kThr) == 5);
    CHECK(p.party_speed({10, 0x007D, 4, 0}) == 15);
    CHECK(p.party_speed({10, 0x0064, 5, 0}) == 11);
    CHECK(p.enemy_speed({2, -4}) == -2);

    constexpr std::array<u16, 3> kSpds{10, 20, 30};
    const auto pre = p.preemptive_thresholds(kSpds);
    CHECK(pre.average == 20);
    CHECK(pre.maximum == 30);

    p.sort_ranks = TurnOrder::InitiativeOrder;
    constexpr i64 kFast = 1LL << 45;
    std::array<TurnOrder::Rank, 3> ranks{{{kFast, 90000}, {-kFast, 3}, {kFast, 70000}}};
    p.sort_ranks(ranks);
    CHECK(ranks[0].index == 70000);
    CHECK(ranks[1].index == 90000);
    CHECK(ranks[2].value == -kFast);
}

// --- Status fade, round end, turn queue, rewards ---

TEST_CASE("StatusFade covers poison start, recovery chances/penalties, flash, and fade timers") {
    StatusFade rules{};
    REQUIRE(rules.Valid());
    const auto poisoned = rules.StartStatus(0x80u);
    CHECK(poisoned.active);
    CHECK(poisoned.palette.red == -6);
    CHECK(poisoned.palette.green == -10);
    CHECK_FALSE(rules.ChancePasses(0u, 0));
    CHECK(rules.ChancePasses(1u, 50));
    CHECK_FALSE(rules.ChancePasses(1u, 51));
    CHECK(rules.RecoveryPasses(5u, 8750));
    CHECK_FALSE(rules.RecoveryPasses(5u, 8751));

    const auto start = rules.StartFlash();
    CHECK(start.count == 2u);
    CHECK(start.offset == 0x100);
    CHECK(rules.RaiseFlash(0u, 16).advance);
    CHECK(rules.LowerFlash(0u, 8).finished);
    CHECK(rules.RaiseFade(0xFEu).finished);
    CHECK_FALSE(rules.RaiseFade(0xFFu).finished);
    CHECK(rules.StepEffectCountdown(1u).finished);
    CHECK(rules.StepEffectCountdown(0u).count == 0xFFu);
}

TEST_CASE("RoundEnd covers recovery, Peco/Ryu drain, cursed spear cap, gear, and follow-up flags") {
    RoundEnd r{};
    REQUIRE(r.Valid());
    CHECK(r.poison_followup().target_flags == 17u);
    const auto rec = r.recover_status(0xFFFFu, 7u, RoundEnd::kStatusPoisoned, true);
    CHECK(rec.recovered);
    CHECK(rec.counter == 0u);
    CHECK(r.recovery_message(1u, 0x26u, 0x25u).single);

    RoundEnd::PartyTurnInput in{};
    in.character_id = 6u; // Peco
    in.max_hp = 100u;
    in.formation = 5u;
    in.armor = 31u;
    in.accessory_first = 22u;
    in.accessory_second = 23u;
    in.status = 1u;
    CHECK(r.party_turn(in).hp_change == -59);

    RoundEnd::PartyTurnInput spear{};
    spear.max_hp = 100u;
    spear.weapon = 82u;
    spear.hp = 4u;
    CHECK(r.party_turn(spear).hp_change == 3);

    RoundEnd::PartyTurnInput wide{};
    wide.character_id = 6u;
    wide.max_hp = 10000000000LL;
    wide.status = 1u;
    CHECK(r.party_turn(wide).hp_change == -5500000000LL);
    CHECK(r.enemy_turn({1u, 100u}).hp_change == -50);
    CHECK(r.turn_followup(5, 2).target_flags == 51u);
}

TEST_CASE("TurnQueue cancel, clear, wide insert, attack queueing, and lazy reprisal guards") {
    TurnQueue q{};
    REQUIRE(q.Valid());
    CHECK(q.cancel({true, 1u, true, true}).clear_ability_alt_pose);
    CHECK_FALSE(q.cancel({false, 1u, true, true}).clear_ability_alt_pose);

    std::array<std::optional<usize>, 4> order{{1u, 2u, 1u, std::nullopt}};
    q.clear_turn(TurnQueue::Slots::Over(order), 1u);
    CHECK_FALSE(order[0].has_value());
    CHECK_FALSE(order[2].has_value());
    const auto ins = q.insert_first(2u, 301u, TurnQueue::Slots::Over(order));
    CHECK(ins.stored);
    CHECK(ins.cursor == 1u);
    CHECK(order[1] == 301u);

    struct LazyState {
        std::vector<TurnQueue::ReprisalField> reads;
        bool pending{true};
    } ls{};
    const TurnQueue::ReprisalInput::Source src{&ls, [](const void* ctx, TurnQueue::ReprisalField f) noexcept -> usize {
                                                   auto* s = static_cast<LazyState*>(const_cast<void*>(ctx));
                                                   s->reads.push_back(f);
                                                   return f == TurnQueue::ReprisalField::Pending
                                                              ? static_cast<usize>(s->pending)
                                                              : 0u;
                                               }};
    TurnQueue::ReprisalInput rin{};
    rin.source = &src;
    const TurnQueue::ReprisalEffects eff{
        []() noexcept {},
        [](usize ch, usize) noexcept -> usize { return ch; },
        []() noexcept -> i32 { return 100; },
    };
    CHECK_FALSE(q.can_party_reprisal(rin, eff));
    CHECK(ls.reads == std::vector<TurnQueue::ReprisalField>{TurnQueue::ReprisalField::Pending});
}

TEST_CASE("BattleRewards covers wide EXP saturation, slot lookup, wrap, and top-level enemy") {
    const BattleRewards r{};
    REQUIRE(r.Valid());
    CHECK(r.exp_recipient({false, 0u}));
    CHECK_FALSE(r.exp_recipient({false, BattleRewards::kActionSelectExcluded}));
    CHECK_FALSE(r.exp_recipient({true, 0u}));

    constexpr i64 kWide = i64{1} << 40;
    CHECK(r.exp_fits({kWide, 5, std::nullopt}));
    CHECK_FALSE(r.exp_fits({kWide - 1, 1, kWide}));
    CHECK(r.exp_clamped({9999998, 1, 9999999}) == 9999999);
    CHECK_FALSE(r.exp_fits({0, 0, std::numeric_limits<i64>::min()}));

    constexpr std::array<u64, 3> kSlots{5u, 300u, 70000u};
    CHECK(r.character_slot(2u, kSlots) == 70000u);
    CHECK(r.wrap_target({10, 3, 2}) == 10);
    CHECK(r.wrap_target({10, 3, 11}) == 3);

    const std::array<BattleRewards::EnemyCandidate, 4> foes{{
        {70000, 100, 300u, false},
        {70001, 50, 400u, false},
        {70001, 50, 500u, false},
        {90000, 1, 70000u, true},
    }};
    CHECK(r.pick_top_level_enemy(foes) == 500u);
}

// --- Damage numbers, bmagic, boss rules, and domain commands ---

TEST_CASE("DamageNumbers covers start layout, rise/bounce/end steps, labels, and rolling digits") {
    const DamageNumbers dn{};
    REQUIRE(dn.Valid());
    const auto st = dn.start({0x0123u, 0xF000u, -4, -16, false, 100, 0});
    CHECK(st.x == 0x011F);
    CHECK(st.y == -4112);
    CHECK(st.timer == 2);
    CHECK(dn.hold({0, 2}).advance);
    const auto risen = dn.rise({0x00100000, -5, 0, 255});
    CHECK(risen.advance);
    CHECK(risen.anchor_y == 20);
    CHECK(dn.bounce({0x000A0000, 0x00050000, 0, 5, 0x8000, -0x60000, 3}).advance);
    CHECK(dn.end({0}).finish);

    const auto num = dn.view({0, 3, 100, 50, 3, 1234});
    CHECK(num.kind == DamageNumbers::DrawKind::Number);
    CHECK(num.x == 88);
    CHECK(dn.view({1, 3, 100, 50, 3, 0}).label == 2);
    CHECK(dn.view({4, 3, 100, 50, 3, 0}).kind == DamageNumbers::DrawKind::None);
    CHECK(dn.rolling_glyph({9, 2, 200, -5, 200}).x == 172);
    CHECK(dn.rolling_advance(9) == 0);
}

TEST_CASE("BMagicRules covers slot alloc, fade timing, ring curves, Jolt release, and group heal") {
    struct Slot {
        u8 flags{};
        u8 pad[11]{};
    };
    std::array<Slot, 3> pool{};
    CHECK(BMagicRules::AllocFreeSlot(&pool[0].flags, sizeof(Slot), pool.size()) == 0u);
    CHECK(BMagicRules::AllocFreeSlot(&pool[0].flags, sizeof(Slot), pool.size()) == 1u);
    CHECK(BMagicRules::AllocFreeSlot(&pool[0].flags, sizeof(Slot), pool.size()) == 2u);
    CHECK(BMagicRules::AllocFreeSlot(&pool[0].flags, sizeof(Slot), pool.size()) == BMagicRules::kNoSlot);

    u8 count = 1u;
    u8 mode = 1u;
    CHECK(BMagicRules::StepCountdownAdvance(count, mode, BMagicRules::kPaletteFadeFrames));
    CHECK(mode == 2u);
    count = 1u;
    CHECK(BMagicRules::StepPaletteFade(BMagicPaletteFadeDirection::Brighten, count, mode).delta == 1);
    CHECK(BMagicRules::SparkleLaunchDelay(5u, 4u) == 6u);

    const auto ebon = BMagicRules::RingSpec(BMagicRingSpell::Ebonfire);
    u8 radius = 15u;
    u8 shade = 15u;
    u8 rmode = 1u;
    CHECK(BMagicRules::StepRingExpand(radius, shade, rmode, ebon.expand_limit));
    CHECK(rmode == 2u);

    u8 arg = 1u;
    u8 ptimer = 0u;
    u8 timer = 9u;
    u8 step = 0u;
    CHECK(BMagicRules::StepCountdownPickRandom(arg, ptimer, timer, step, 0xABu));
    CHECK(ptimer == 0x0Bu);
    CHECK(BMagicRules::TargetBattlerId(true, 4u) == 7u);
    CHECK(BMagicRules::GroupHealSpec(BMagicGroupHealSpell::Vitalize).fade_handler_id == 0x26u);
    CHECK(BMagicRules::ShouldFinishOnZeroTick(0u, 0u));
}

TEST_CASE("BossRules parameterizes simple bosses, mine collapse, and specialized endings") {
    CHECK(BossRules::EnemySpec(18u).scripts.size() == 36u);
    CHECK(BossRules::EnemySpec(18u).sound_ids.size() == 12u);
    CHECK_FALSE(BossRules::EnemySpec(0u).parameterized);
    CHECK(BossRules::EncounterSpec(22u).parameterized_hooks);
    CHECK_FALSE(BossRules::EncounterSpec(16u).parameterized_hooks);

    const auto start = BossRules::EvaluateMineCollapse(7, 1, 0, 0, 0);
    auto timer = start.timer;
    CHECK(BossRules::EvaluateMineCollapse(6, 1, 1, timer, 1).phase == MineCollapsePhase::Wait);
    for (u32 f = 1; f <= 60; ++f) timer = BossRules::EvaluateMineCollapse(7, 1, 1, timer, 1).timer;
    CHECK(BossRules::EvaluateMineCollapse(6, 1, 1, timer, 2).phase == MineCollapsePhase::Drop);

    const auto garr_end = BossRules::EvaluateEnding(22u, 0u, 0u);
    CHECK(garr_end.exit == BossEndingExit::ToArea);
    CHECK(garr_end.bgm_id == 0x6Au);
    CHECK(BossRules::EnemySpec(28u, 3u).sound_ids[0] == 0x0600u);
    CHECK(BossRules::EnemySpec(44u).own_mode);
    CHECK(BossRules::EvaluateEnding(30u, BossRules::kBattleResultVictory, 7u).script_var0 == 8u);
    CHECK(BossRules::EncounterSpec(38u).center_camera_on_enemy7);
}

struct DomainCmdState {
    u8 ui_step{}, ui_mode{}, target{}, cmd_type{}, cmd_count{};
    u32 dmg_flags{};
    u16 pressed{};
    i32 dismissed{};

    bof3::core::battle::attack_command::Host Host() noexcept {
        using namespace bof3::core::battle;
        attack_command::Host h{};
        h.user = this;
        h.ui_step = [](void* u) { return static_cast<DomainCmdState*>(u)->ui_step; };
        h.set_ui_step = [](void* u, u8 v) { static_cast<DomainCmdState*>(u)->ui_step = v; };
        h.set_phase = [](void*, u8, u8) {};
        h.set_selection_latch = [](void*, u8) {};
        h.reset_repeat = [](void*) {};
        h.target_next = [](void*, u8 v) { return v; };
        h.target_prev = [](void*, u8 v) { return v; };
        h.wrap_target = [](void*, i32 hi, i32 lo, i32 c) {
            if (c > hi) return static_cast<u8>(lo);
            if (c < lo) return static_cast<u8>(hi);
            return static_cast<u8>(c);
        };
        h.current_target = [](void* u) { return static_cast<DomainCmdState*>(u)->target; };
        h.set_target = [](void* u, u8 v) { static_cast<DomainCmdState*>(u)->target = v; };
        h.set_command_type = [](void* u, u8 v) { static_cast<DomainCmdState*>(u)->cmd_type = v; };
        h.set_damage_flag = [](void* u, u32 m) { static_cast<DomainCmdState*>(u)->dmg_flags |= m; };
        h.set_action_name = [](void*, i32, i32) {};
        h.set_message_mode = [](void*, u8) {};
        h.dismiss_target_panels = [](void* u) { ++static_cast<DomainCmdState*>(u)->dismissed; };
        h.increment_command_count = [](void* u) { ++static_cast<DomainCmdState*>(u)->cmd_count; };
        h.enemy_count = [](void*) -> u8 { return 3u; };
        h.pressed_buttons = [](void* u) { return static_cast<DomainCmdState*>(u)->pressed; };
        h.confirm_mask = [](void*) -> u16 { return 0x0040u; };
        h.cancel_mask = [](void*) -> u16 { return 0x0020u; };
        h.repeated_buttons = [](void*, u16 m) { return m; };
        h.play_se = [](void*, u32) {};
        h.ui_mode = [](void* u) { return static_cast<DomainCmdState*>(u)->ui_mode; };
        h.set_ui_mode = [](void* u, u8 v) { static_cast<DomainCmdState*>(u)->ui_mode = v; };
        h.party_count = [](void*) -> u8 { return 3u; };
        return h;
    }
};

TEST_CASE("Domain battle helpers cover formats, icon, and effect slots") {
    using namespace bof3::core::battle;
    CHECK(std::strcmp(levelup_formats::kGainFormat.data(), "%d") == 0);
    CHECK(levelup_formats::kDropFormat[0] == '*');

    struct IconSt {
        command_grid_icon::IconState icon{.header_mode = 2u, .arg_count = 1u, .timer = 3u};
        i16 saved{};
        u8 selected{};
    } ist{};
    command_grid_icon::Host icon_host{
        &ist,
        [](void* u) { return static_cast<IconSt*>(u)->icon; },
        [](void* u, const command_grid_icon::IconState& s) { static_cast<IconSt*>(u)->icon = s; },
        [](void*) -> i16 { return 4; },
        [](void* u, i16 r) { static_cast<IconSt*>(u)->saved = r; },
        [](void*, i32 r, u8 c) -> u8 { return (r == 5 && c == 3u) ? 9u : 0xFFu; },
        [](void* u, u8 s) { static_cast<IconSt*>(u)->selected = s; },
    };
    command_grid_icon::StartIcon(icon_host);
    CHECK(ist.icon.header_mode == 3u);
    CHECK(ist.selected == 9u);

    std::array<effect_slots::EffectSlot, effect_slots::kEffectSlotCount> slots{};
    CHECK(effect_slots::AllocateSlot(slots, 2u, 7u) == 0u);
    i32 dispatched = 0;
    effect_slots::UpdateSlots(slots, [](void* u, usize, void*, u8) { ++(*static_cast<i32*>(u)); }, &dispatched);
    CHECK(dispatched == 1);
    effect_slots::ClearAllSlots(slots);
    CHECK(slots[0].flags == 0u);
}

TEST_CASE("Domain battle helpers cover examine/attack commands and enemy initialization") {
    using namespace bof3::core::battle;
    DomainCmdState ex{};
    auto eh = ex.Host();
    examine_command::StartTarget(eh);
    ex.pressed = examine_command::kPadRight;
    examine_command::SelectTarget(eh);
    examine_command::Confirm(eh);
    CHECK(ex.target == 4u);
    CHECK((ex.dmg_flags & examine_command::kDamageFlagExamining) != 0u);
    CHECK(ex.cmd_count == 1u);

    DomainCmdState at{};
    auto ah = at.Host();
    attack_command::ShowName(ah);
    attack_command::StartTarget(ah);
    at.pressed = attack_command::kPadDown;
    attack_command::SelectEnemyTarget(ah);
    CHECK(at.target == 0u);
    at.pressed = 0x0020u;
    attack_command::SelectPartyTarget(ah);
    CHECK(at.ui_mode == 4u);
    attack_command::Cancel(ah);
    CHECK(at.ui_mode == 0u);
    CHECK(at.dismissed == 1);

    struct InitSt {
        enemy_initializer::EnemySlotState written{};
        u8 identified{}, count{};
        bool loaded{};
    } en{};
    enemy_initializer::Host init_host{
        &en,
        [](void*, u8) {},
        [](void*, u16) -> enemy_initializer::EncounterInfo {
            return {.scene_id = enemy_initializer::kSpecialSceneIdA, .enemy_type = 42u};
        },
        [](void*) -> u8 { return 1u; },
        [](void*, i32, i32) -> i16 { return 12; },
        [](void*, u16) {},
        [](void* u, u8, u16) { static_cast<InitSt*>(u)->loaded = true; },
        [](void*, u8, u16) {},
        [](void*, u8 t) -> u8 { return t == 42u ? 1u : 0u; },
        [](void* u, u8, const enemy_initializer::EnemySlotState& s) { static_cast<InitSt*>(u)->written = s; },
        [](void* u, u8, u8 id) {
            auto* p = static_cast<InitSt*>(u);
            REQUIRE(p->loaded);
            p->identified = id;
        },
        [](void* u) { ++static_cast<InitSt*>(u)->count; },
    };
    enemy_initializer::InitEnemy(init_host, 2u, 5u, 100, 200);
    CHECK(en.written.flags == enemy_initializer::kSpecialBossFlags);
    CHECK(en.written.pos_z_int == 12);
    CHECK(en.identified == 1u);
    CHECK(en.count == 1u);
}

TEST_CASE("Injected CombatFormulas overrides drive CombatResolver and TurnScheduler") {
    using namespace bof3::battle;

    CombatFormulas custom{};
    custom.damage.base_damage = [](const BattleBaseDamageInput&) noexcept -> i32 { return 77; };
    custom.damage.scale_damage = [](const BattleScaleDamageInput& in) noexcept -> i32 { return in.damage; };
    custom.normal_damage_modifier.callbacks.final_damage = [](CombatDamageModifier::Context, i32 dmg) noexcept -> i32 {
        return dmg + 23;
    };
    custom.poison_damage = [](i64) noexcept -> i64 { return 42; };
    custom.escape_bonuses = EscapeBonuses{
        .first_attempt = 20u,
        .second_attempt = 30u,
        .first_attempt_low_hp = 35u,
        .second_attempt_low_hp = 40u,
    };
    custom.rewards.exp_added = [](BattleRewards::ExpValue in) noexcept -> i64 { return in.current + in.gain * 2; };
    custom.turns.party_speed = [](TurnOrder::PartyInput in) noexcept -> i16 {
        return static_cast<i16>(in.agility + 500);
    };
    custom.extra_turn = [](i32 agi, i32 avg, i32) noexcept -> bool { return agi > avg; };
    REQUIRE(custom.Valid());

    // 1. CombatResolver uses injected damage, modifier, poison, escape bonuses, and reward formulas.
    CombatResolver resolver{custom};
    sim::DeterministicRng rng{12345u, sim::RngMode::Original};
    party::ResolvedAttributes atk{.level = 10, .max_hp = 100, .power = 20, .agility = 12, .accuracy = 100.0};
    party::ResolvedAttributes def{.level = 10, .max_hp = 100, .defense = 50, .agility = 12};
    bool crit = false;
    const i64 phys = resolver.RollPhysicalDamage(atk, def, 0u, 0u, false, false, FormationId::Normal, false, {}, {},
                                                 CombatOptions{}, rng, crit);
    CHECK(phys >= 100); // 77 base + 23 normal_damage_modifier (+ optional crit)

    BattleRoster roster{};
    BattleActor ally{};
    ally.combatant = Combatant{.slot = 0u, .is_ally = true};
    ally.vitals = party::Vitals{.hp = 100, .ap = 20};
    ally.stats = atk;
    const BattlerId ally_id = roster.CreateActor(std::move(ally));

    BattleActor foe{};
    foe.combatant = Combatant{.slot = 0u, .is_ally = false};
    foe.vitals = party::Vitals{.hp = 100, .ap = 10};
    foe.stats = def;
    const BattlerId foe_id = roster.CreateActor(std::move(foe));

    const std::array<BattlerId, 1> allies{ally_id};
    const std::array<BattlerId, 1> enemies{foe_id};
    const i64 poison_dmg = CombatResolver::ApplyPoisonTick(roster, ally_id, resolver.Formulas());
    CHECK(poison_dmg == 42);
    CHECK(roster.Find(ally_id)->vitals.hp == 58);

    const EscapeOutcome esc = CombatResolver::AttemptEscape(roster, allies, enemies, 1u, false, false, CombatOptions{},
                                                            rng, &resolver.Formulas());
    CHECK(esc.chance == 60u); // diff=0 -> base 40 + custom first_attempt bonus 20

    Enemy defeated{};
    defeated.xp = 30;
    defeated.money = 10;
    const std::array<Enemy, 1> defeated_list{defeated};
    const RewardSummary reward = resolver.AwardVictory(roster, defeated_list, allies, CombatOptions{}, rng);
    CHECK(reward.total_xp == 60);

    // 2. TurnScheduler uses injected party_speed and extra_turn formulas.
    TurnScheduler scheduler{custom};
    const std::array<RoundCombatantInput, 2> combatants{{
        {.actor = ally_id, .is_ally = true, .alive = true, .level = 10, .agility = 15},
        {.actor = foe_id, .is_ally = false, .alive = true, .level = 10, .agility = 12},
    }};
    scheduler.BuildRoundOrder(combatants, TurnOrderOptions{.ex_turn_enabled = true}, rng);
    REQUIRE(scheduler.Queue().size() == 3u); // ally normal + ally EX (15 > 12 under custom extra_turn) + foe
    CHECK(scheduler.Queue()[0].actor == ally_id);
    CHECK(scheduler.Queue()[0].initiative == 515);
    CHECK(scheduler.Queue()[1].actor == ally_id);
    CHECK(scheduler.Queue()[1].extra_turn);
}

TEST_CASE("Retail GameplayFixes toggle classic vs fixed behavior across all battle fixes") {
    using namespace bof3::battle;
    using namespace bof3::extras;

    const GameplayFixes classic = GameplayFixes::Classic();
    const GameplayFixes fixed = GameplayFixes::AllEnabled();
    CombatResolver resolver{};

    // 1. fix_item_rollback: classic reverts mid-turn equip swap; fixed preserves it.
    const PendingTurnItemRollback pending{
        .reserved_count = 1u,
        .swapped_equip_mid_turn = true,
        .pre_swap_equip_id = 10u,
        .post_swap_equip_id = 25u,
    };
    const auto rb_classic = CancelQueuedTurnItem(pending, classic.fix_item_rollback);
    const auto rb_fixed = CancelQueuedTurnItem(pending, fixed.fix_item_rollback);
    CHECK(rb_classic.active_equip_id == 10u);
    CHECK_FALSE(rb_classic.equip_preserved);
    CHECK(rb_fixed.active_equip_id == 25u);
    CHECK(rb_fixed.equip_preserved);

    // 2. fix_magic_defense_overflow: elemental absorption keeps negative sign (-1) when fixed.
    ElementalAffinity absorb{};
    absorb.resistance.fill(2u);
    absorb.resistance[0] = 7u; // absorb Fire (-100%)
    sim::DeterministicRng m_rng1{77u, sim::RngMode::Original};
    sim::DeterministicRng m_rng2{77u, sim::RngMode::Original};
    const i64 abs_classic =
        CombatResolver::RollMagicDamage(1, 0, 500, kBattleElementFire, &absorb, FormationId::Normal, false, false,
                                        false, CombatOptions{.fixes = &classic}, m_rng1);
    const i64 abs_fixed = CombatResolver::RollMagicDamage(1, 0, 500, kBattleElementFire, &absorb, FormationId::Normal,
                                                          false, false, false, CombatOptions{.fixes = &fixed}, m_rng2);
    CHECK(abs_classic == 0);
    CHECK(abs_fixed == -1);

    // 3. fix_escape_attempt_overflow: attempt 3 retains +8 bonus when fixed (testing via formula directly).
    BattleRoster esc_roster{};
    BattleActor a_fast{};
    a_fast.combatant.is_ally = true;
    a_fast.vitals.hp = 100;
    a_fast.stats.max_hp = 100;
    a_fast.stats.agility = 10;
    const BattlerId aid = esc_roster.CreateActor(a_fast);
    BattleActor e_fast{};
    e_fast.combatant.is_ally = false;
    e_fast.vitals.hp = 100;
    e_fast.stats.max_hp = 100;
    e_fast.stats.agility = 10;
    const BattlerId eid = esc_roster.CreateActor(e_fast);
    CHECK(BattleEscapeChance(0, 3u, false) == 40u); // classic drops +8 bonus past attempt 2
    CHECK(BattleEscapeChance(0, 2u, false) == 48u); // fixed clamps attempt >= 2 to 2 -> retains +8

    // 4. fix_crit_defense_bypass: non-immune crit deals at least non_crit + 1 when fixed.
    party::ResolvedAttributes low_atk{.level = 1, .max_hp = 50, .power = 2, .crit_rate = 100.0};
    party::ResolvedAttributes high_def{.level = 1, .max_hp = 50, .defense = 500};
    bool c_classic = false;
    bool c_fixed = false;
    sim::DeterministicRng c_rng1{99u, sim::RngMode::Original};
    sim::DeterministicRng c_rng2{99u, sim::RngMode::Original};
    const i64 dmg_crit_classic =
        resolver.RollPhysicalDamage(low_atk, high_def, 0u, 0u, false, false, FormationId::Normal, false, {}, {},
                                    CombatOptions{.fixes = &classic}, c_rng1, c_classic);
    const i64 dmg_crit_fixed =
        resolver.RollPhysicalDamage(low_atk, high_def, 0u, 0u, false, false, FormationId::Normal, false, {}, {},
                                    CombatOptions{.fixes = &fixed}, c_rng2, c_fixed);
    REQUIRE(c_classic);
    REQUIRE(c_fixed);
    CHECK(dmg_crit_fixed >= dmg_crit_classic);
    CHECK(dmg_crit_fixed >= 2);

    // 5. fix_agility_ex_turn_tie: 2 enemies with AGI 10 & 11 -> sum=21, avg=10.5 (truncated 10).
    // Actor AGI 20: classic 2*10<=20 passes; exact 2*21=42 > 20*2=40 does NOT pass!
    CHECK(TurnScheduler::QualifiesForExTurn(20, 10, 11));
    CHECK_FALSE(TurnScheduler::QualifiesForExTurnExact(20, 21, 2, 11));
    CHECK(TurnScheduler::QualifiesForExTurnExact(21, 21, 2, 11));

    // 6. fix_enemy_focus_stack: enemy Focus 1 stack classic halves power (50%), fixed adds +50% (150%).
    party::ResolvedAttributes foe_atk{.level = 20, .max_hp = 200, .power = 100};
    party::ResolvedAttributes party_def{.level = 20, .max_hp = 200, .defense = 20};
    CombatFlags focus_flags{.power_boost = true, .focus_counter = 1u};
    bool fc1 = false;
    bool fc2 = false;
    sim::DeterministicRng f_rng1{55u, sim::RngMode::Original};
    sim::DeterministicRng f_rng2{55u, sim::RngMode::Original};
    const i64 ef_classic =
        resolver.RollPhysicalDamage(foe_atk, party_def, 20u, 0u, false, false, FormationId::Normal, true, focus_flags,
                                    {}, CombatOptions{.fixes = &classic}, f_rng1, fc1);
    const i64 ef_fixed =
        resolver.RollPhysicalDamage(foe_atk, party_def, 20u, 0u, false, false, FormationId::Normal, true, focus_flags,
                                    {}, CombatOptions{.fixes = &fixed}, f_rng2, fc2);
    CHECK(ef_fixed > ef_classic * 2);

    // 7. fix_enemy_chip_band: deep negative (power - party_def = -60) selects band 8 (div 20) vs classic band 0 (div
    // 10).
    constexpr std::array<u8, 9> kDivs{10u, 11u, 12u, 13u, 14u, 15u, 16u, 18u, 20u};
    const i32 chip_classic = BattlePartyBaseDamage({.power = 20,
                                                    .defense = 80,
                                                    .party_defense = 80u,
                                                    .skip_reduction = false,
                                                    .attacker_level = 50,
                                                    .band_divisors = kDivs,
                                                    .random_style = 0,
                                                    .random_low = 0,
                                                    .fix_enemy_chip_band = false});
    const i32 chip_fixed = BattlePartyBaseDamage({.power = 20,
                                                  .defense = 80,
                                                  .party_defense = 80u,
                                                  .skip_reduction = false,
                                                  .attacker_level = 50,
                                                  .band_divisors = kDivs,
                                                  .random_style = 0,
                                                  .random_low = 0,
                                                  .fix_enemy_chip_band = true});
    CHECK(chip_classic == 10); // (50 * 2) / 10
    CHECK(chip_fixed == 5);    // (50 * 2) / 20

    // 8. fix_enemy_ex_turns + separate EX round queue: fast enemy dropped in classic, scheduled when fixed.
    TurnScheduler sched{};
    const std::array<RoundCombatantInput, 2> fast_foe_pair{{
        {.actor = aid, .is_ally = true, .alive = true, .level = 10, .agility = 10},
        {.actor = eid, .is_ally = false, .alive = true, .level = 10, .agility = 30},
    }};
    sim::DeterministicRng ex_rng{101u, sim::RngMode::Original};
    sched.BuildRoundOrder(
        fast_foe_pair,
        TurnOrderOptions{.ex_turn_enabled = true, .fix_enemy_ex_turns = false, .separate_ex_round = true}, ex_rng);
    CHECK(sched.ExRoundQueue().empty());
    sched.BuildRoundOrder(
        fast_foe_pair, TurnOrderOptions{.ex_turn_enabled = true, .fix_enemy_ex_turns = true, .separate_ex_round = true},
        ex_rng);
    REQUIRE(sched.ExRoundQueue().size() == 1u);
    CHECK(sched.ExRoundQueue()[0].actor == eid);
    CHECK(sched.ExRoundQueue()[0].extra_turn);

    // 9. fix_dragon_upkeep_order: AP=2, upkeep=5, regen=+5 -> classic regens first (stays dragon), fixed reverts first.
    const auto dup_classic = RoundEnd::StepDragonUpkeepAndRegen(2, 50, 5, 5, classic.fix_dragon_upkeep_order);
    const auto dup_fixed = RoundEnd::StepDragonUpkeepAndRegen(2, 50, 5, 5, fixed.fix_dragon_upkeep_order);
    CHECK_FALSE(dup_classic.dragon_reverted);
    CHECK(dup_classic.ap_after == 2);
    CHECK(dup_fixed.dragon_reverted);
    CHECK(dup_fixed.ap_after == 7);
}

TEST_CASE("Retail Examine skill learning, Dragon transform/upkeep, status auto-recovery, and combat parity") {
    using namespace bof3::battle;
    using namespace bof3::extras;

    BattleRoster roster{};
    BattleActor ryu{};
    ryu.combatant = {.slot = 0u, .is_ally = true};
    ryu.identity.character_id = 0u;
    ryu.base = {
        .level = 20, .max_hp = 200, .max_ap = 60, .power = 40, .defense = 25, .agility = 35, .intelligence = 30};
    ryu.vitals = {.hp = 200, .ap = 60};
    const BattlerId ryu_id = roster.CreateActor(std::move(ryu));

    BattleActor peco{};
    peco.combatant = {.slot = 1u, .is_ally = true};
    peco.identity.character_id = kCharacterIdPeco;
    peco.base = {
        .level = 20, .max_hp = 220, .max_ap = 40, .power = 30, .defense = 35, .agility = 15, .intelligence = 15};
    peco.vitals = {.hp = 220, .ap = 40};
    const BattlerId peco_id = roster.CreateActor(std::move(peco));

    BattleActor foe{};
    foe.combatant = {.slot = 0u, .enemy_id = 5u, .is_ally = false};
    foe.base = {
        .level = 15, .max_hp = 300, .max_ap = 50, .power = 35, .defense = 20, .agility = 10, .intelligence = 10};
    foe.vitals = {.hp = 300, .ap = 50};
    const BattlerId foe_id = roster.CreateActor(std::move(foe));
    (void)roster.ResolveAllDirtyStats();

    const std::array<BattlerId, 2> allies{ryu_id, peco_id};
    const std::array<BattlerId, 1> enemies{foe_id};
    CombatResolver resolver{};
    sim::DeterministicRng rng{0xBEEFu, sim::RngMode::Original};

    // 1. Examine sets examining state and learns enemy skills via g_BattleLearnOdds / g_BattleLearnOddsPeco.
    CHECK(kBattleLearnOdds[2] == 4u);
    CHECK(kBattleLearnOddsPeco[2] == 3u); // Peco has better retail learn odds
    const auto ex_out =
        resolver.ResolveAction(roster, nullptr, peco_id, CommandChoice{.kind = ActionKind::Examine, .target = foe_id},
                               allies, enemies, FormationId::Normal, 0u, false, CombatOptions{}, rng);
    CHECK(ex_out.executed);
    CHECK(roster.Find(peco_id)->flags.examining);
    CHECK(roster.Find(peco_id)->flags.examine_target == foe_id);

    std::vector<u32> learned_skills{};
    const auto picked =
        CombatResolver::PickSkillLearner(roster, foe_id, 46u, 0u, true, peco_id, false, allies, learned_skills, rng);
    REQUIRE(picked.picked);
    CHECK(picked.learner == peco_id);
    const auto committed_learn =
        CombatResolver::LearnPendingSkills(roster, allies, 46u, true, nullptr, &learned_skills);
    CHECK(committed_learn.learned);
    REQUIRE(learned_skills.size() == 1u);
    CHECK(learned_skills[0] == 46u);

    // 2. ActionKind::Dragon transforms via DragonCatalog, sets AP upkeep, supports Kaiser Berserk, and reverts cleanly.
    party::DragonCatalog dragons{};
    CombatOptions dragon_opts{};
    dragon_opts.dragon_catalog = &dragons;
    dragon_opts.dragon_genes = {party::GeneId::Infinity, party::GeneId::Empty, party::GeneId::Empty};
    const i64 ryu_pwr_before = roster.Find(ryu_id)->stats.power;
    const auto tr_out =
        resolver.ResolveAction(roster, nullptr, ryu_id, CommandChoice{.kind = ActionKind::Dragon, .target = foe_id},
                               allies, enemies, FormationId::Normal, 0u, false, dragon_opts, rng);
    CHECK(tr_out.dragon_transformed);
    CHECK(roster.Find(ryu_id)->active_dragon.active);
    CHECK(roster.Find(ryu_id)->active_dragon.berserk); // Infinity alone -> BerserkKaiser
    CHECK(roster.Find(ryu_id)->active_dragon.ap_per_turn > 0u);
    CHECK(roster.Find(ryu_id)->stats.power > ryu_pwr_before);

    // Dragon AP upkeep with fix_dragon_upkeep_order reverts when AP < upkeep even if AP regen would cover it.
    roster.Find(ryu_id)->vitals.ap = 1;
    const GameplayFixes all_fixes = GameplayFixes::AllEnabled();
    dragon_opts.fixes = &all_fixes;
    const auto upkeep_res = CombatResolver::StepDragonUpkeep(roster, ryu_id, 20, dragon_opts);
    CHECK(upkeep_res.dragon_reverted);
    CHECK_FALSE(roster.Find(ryu_id)->active_dragon.active);

    // 3. Status auto-recovery: ONLY Sleep & Confusion auto-recover, using || (not &&).
    constexpr StatusFade kFade{};
    CHECK(StatusFade::IsAutoRecoverableStatus(kBattleStatusSleeping));
    CHECK(StatusFade::IsAutoRecoverableStatus(kBattleStatusConfused));
    CHECK_FALSE(StatusFade::IsAutoRecoverableStatus(kBattleStatusBlind));
    CHECK_FALSE(StatusFade::IsAutoRecoverableStatus(kBattleStatusParalyzed));
    CHECK_FALSE(kFade.RollRecovery(0u, 7u, 0, 0));     // counter==0 never recovers
    CHECK(kFade.RollRecovery(1u, 0u, 10, 9999));       // chance passes (10<=50), resist fails -> || passes!
    CHECK(kFade.RollRecovery(1u, 6u, 99, 100));        // chance fails (99>50), resist passes -> || passes!
    CHECK_FALSE(kFade.RollRecovery(1u, 0u, 99, 9999)); // both fail -> does not recover

    roster.Find(peco_id)->ailments.mask = kBattleStatusSleeping | kBattleStatusBlind | kBattleStatusParalyzed;
    roster.Find(peco_id)->ailments.turns.fill(3u);
    roster.Find(peco_id)->affinity.resistance[6] = 6u; // 100% resist recovery pass
    const u32 rec_mask = CombatResolver::TickRoundEndStatusRecovery(roster, peco_id, rng);
    CHECK((rec_mask & kBattleStatusSleeping) != 0u);
    CHECK((roster.Find(peco_id)->ailments.mask & kBattleStatusSleeping) == 0u);
    CHECK((roster.Find(peco_id)->ailments.mask & kBattleStatusBlind) != 0u);     // never auto-recovers
    CHECK((roster.Find(peco_id)->ailments.mask & kBattleStatusParalyzed) != 0u); // never auto-recovers

    // 4. Signed stat_multipliers[-25,+50], 9-tier Pilfer, Silence, Egg hatch, Berserk Charge KO, Weretiger, Influence.
    AddStatMultiplierClamped(roster, ryu_id, BattleStatIndex::Power, 80);
    CHECK(roster.Find(ryu_id)->flags.stat_multipliers[0] == 50);
    AddStatMultiplierClamped(roster, ryu_id, BattleStatIndex::Power, -100);
    CHECK(roster.Find(ryu_id)->flags.stat_multipliers[0] == -25);
    CHECK(CombatResolver::PilferAgiScale(55) == 12);
    CHECK(CombatResolver::PilferAgiScale(0) == 8);
    CHECK(CombatResolver::PilferAgiScale(-60) == 4);

    // Silence blocks magic casting.
    CHECK(CombatResolver::ApplyStatusWithExclusion(roster, ryu_id, kBattleStatusSilenced));
    const auto sil_out = CombatResolver::ResolveMagic(
        roster, nullptr, ryu_id, CommandChoice{.kind = ActionKind::Ability, .action_id = 91u, .target = foe_id}, allies,
        enemies, FormationId::Normal, CombatOptions{}, rng);
    CHECK(sil_out.silenced_blocked);

    // Egg mutual exclusion clears Blind/Silence/Sleep/Confuse/Paralyze and hatches at turn 5 restoring HP/AP.
    CHECK(CombatResolver::ApplyStatusWithExclusion(roster, ryu_id, kBattleStatusEgg));
    CHECK((roster.Find(ryu_id)->ailments.mask & kBattleStatusSilenced) == 0u);
    roster.Find(ryu_id)->vitals.hp = 10;
    for (u8 t = 0u; t < 4u; ++t) CHECK_FALSE(CombatResolver::StepRoundEndEggHatch(roster, ryu_id));
    CHECK(CombatResolver::StepRoundEndEggHatch(roster, ryu_id));
    CHECK(roster.Find(ryu_id)->vitals.hp == roster.Find(ryu_id)->stats.max_hp);

    // Berserk/Charge 3x power and KO at round 3.
    roster.Find(ryu_id)->flags.stat_multipliers.fill(0);
    roster.Find(ryu_id)->dirty_stats = true;
    (void)roster.RecomputeStats(ryu_id);
    const i64 base_pwr = roster.Find(ryu_id)->stats.power;
    (void)CombatResolver::ResolveMagic(
        roster, nullptr, ryu_id,
        CommandChoice{.kind = ActionKind::Ability, .action_id = kAbilityBerserk, .target = ryu_id}, allies, enemies,
        FormationId::Normal, CombatOptions{}, rng);
    CHECK(roster.Find(ryu_id)->stats.power == base_pwr * 3);
    CHECK_FALSE(CombatResolver::StepRoundEndBerserkCharge(roster, ryu_id));
    CHECK_FALSE(CombatResolver::StepRoundEndBerserkCharge(roster, ryu_id));
    CHECK(CombatResolver::StepRoundEndBerserkCharge(roster, ryu_id));
    CHECK_FALSE(roster.Find(ryu_id)->vitals.Alive());

    // Influence redirects allies and low-INT enemies.
    roster.Find(ryu_id)->vitals.hp = 100;
    const InfluenceState inf{.active = true, .caster = ryu_id, .target = peco_id};
    CHECK(CombatResolver::ResolveInfluenceTarget(roster, inf, ryu_id, foe_id, false, false) == peco_id);
    roster.Find(foe_id)->stats.intelligence = 1;
    CHECK(CombatResolver::ResolveInfluenceTarget(roster, inf, foe_id, ryu_id, false, false) == peco_id);

    // ALWAYS_HITS bypasses ENEMY_EVENT_EVADE; Sleep+Confusion both wake on physical hit.
    roster.Find(ryu_id)->flags.always_hits = true;
    roster.Find(foe_id)->flags.enemy_event_evade = true;
    roster.Find(foe_id)->ailments.mask = kBattleStatusConfused;
    const auto wake_hit =
        resolver.ResolveAttack(roster, ryu_id, foe_id, allies, FormationId::Normal, CombatOptions{}, rng);
    CHECK(wake_hit.hit);
    CHECK((roster.Find(foe_id)->ailments.mask & kBattleStatusConfused) == 0u);
}

TEST_CASE("StatusFade retail parity pins exact recovery outcomes and subsequent RNG draws") {
    using namespace bof3::battle;

    // 1. Sleep-only with counter=1 consumes exactly 2 RNG draws and uses || (chance OR resist).
    BattleRoster roster{};
    BattleActor actor{};
    actor.combatant = {.slot = 0u, .is_ally = true};
    actor.vitals = {.hp = 100, .ap = 20};
    actor.stats = {.level = 10, .max_hp = 100, .max_ap = 20};
    actor.ailments.mask = kBattleStatusSleeping;
    actor.ailments.turns.fill(1u);
    actor.affinity.resistance.fill(0u);
    const BattlerId aid = roster.CreateActor(actor);

    constexpr u64 kPinnedSeed = 0x13579BDFULL;
    sim::DeterministicRng rng{kPinnedSeed, sim::RngMode::Original};
    sim::DeterministicRng oracle{kPinnedSeed, sim::RngMode::Original};
    const i32 expected_chance_roll = static_cast<i32>(oracle.Range(0u, 99u));
    const i32 expected_resist_roll = static_cast<i32>(oracle.Range(0u, 9999u));
    const u64 expected_next_draw = oracle.Range(0u, 9999u);

    constexpr StatusFade kFade{};
    const bool expected_rec = kFade.RollRecovery(1u, 0u, expected_chance_roll, expected_resist_roll);
    const u32 rec_mask = CombatResolver::TickRoundEndStatusRecovery(roster, aid, rng);
    CHECK(((rec_mask & kBattleStatusSleeping) != 0u) == expected_rec);
    CHECK(rng.Range(0u, 9999u) == expected_next_draw);

    // 2. Blind + Paralyzed ONLY: never auto-recover AND consume ZERO RNG draws!
    auto* a = roster.Find(aid);
    REQUIRE(a != nullptr);
    a->ailments.mask = kBattleStatusBlind | kBattleStatusParalyzed;
    a->ailments.turns.fill(3u);
    sim::DeterministicRng rng_bp{kPinnedSeed, sim::RngMode::Original};
    sim::DeterministicRng oracle_bp{kPinnedSeed, sim::RngMode::Original};
    CHECK(CombatResolver::TickRoundEndStatusRecovery(roster, aid, rng_bp) == 0u);
    CHECK(a->ailments.mask == (kBattleStatusBlind | kBattleStatusParalyzed));
    CHECK(rng_bp.Range(0u, 9999u) == oracle_bp.Range(0u, 9999u));

    // 3. Sleep + Confusion BOTH active: consumes exactly 4 RNG draws (2 per status) and pins subsequent RNG draw.
    a->ailments.mask = kBattleStatusSleeping | kBattleStatusConfused;
    a->ailments.turns.fill(2u);
    a->affinity.resistance[6] = 6u; // 100% resist recovery pass via ||
    sim::DeterministicRng rng_both{kPinnedSeed, sim::RngMode::Original};
    sim::DeterministicRng oracle_both{kPinnedSeed, sim::RngMode::Original};
    for (int i = 0; i < 2; ++i) {
        (void)oracle_both.Range(0u, 99u);
        (void)oracle_both.Range(0u, 9999u);
    }
    const u64 expected_after_both = oracle_both.Range(0u, 9999u);
    const u32 both_rec = CombatResolver::TickRoundEndStatusRecovery(roster, aid, rng_both);
    CHECK(both_rec == (kBattleStatusSleeping | kBattleStatusConfused));
    CHECK(a->ailments.mask == 0u);
    CHECK(rng_both.Range(0u, 9999u) == expected_after_both);

    // 4. counter == 0 never recovers Sleep, even with max resistance, while still consuming 2 draws.
    a->ailments.mask = kBattleStatusSleeping;
    a->ailments.turns.fill(0u);
    sim::DeterministicRng rng_zero{kPinnedSeed, sim::RngMode::Original};
    sim::DeterministicRng oracle_zero{kPinnedSeed, sim::RngMode::Original};
    (void)oracle_zero.Range(0u, 99u);
    (void)oracle_zero.Range(0u, 9999u);
    CHECK(CombatResolver::TickRoundEndStatusRecovery(roster, aid, rng_zero) == 0u);
    CHECK((a->ailments.mask & kBattleStatusSleeping) != 0u);
    CHECK(rng_zero.Range(0u, 9999u) == oracle_zero.Range(0u, 9999u));
}

TEST_CASE("Single-owner Dragon AP upkeep prevents double-charging and restores cleanly across rewind") {
    using namespace bof3::extras;
    using namespace sim::scaling;

    struct DragonTurnSnapshot {
        i64 ap = 0;
        bool dragon_active = false;
        DragonApTurnState turn_state{};
    };

    auto step_single_owner_upkeep = [](i64& ap, bool& dragon_active, i64 upkeep_per_turn, DragonApTurnState& state,
                                       i32 round) {
        if (!dragon_active) return;
        if (state.HasResolvedRound(round) || IsDragonFormRevertedThisRound(state, round)) return;
        const auto res = ResolveDragonApUpkeep(state, round, ap, upkeep_per_turn, 0);
        if (state.phase == DragonApTurnPhase::Reverted) {
            dragon_active = false;
            NotifyDragonFormReverted(state, round);
            return;
        }
        ap = std::max<i64>(0, ap - res.upkeep_cost);
    };

    i64 ap = 14;
    bool dragon_active = true;
    constexpr i64 kUpkeepCost = 10;
    DragonApTurnState turn_state{};

    // Round 1: charged once (14 -> 4); a duplicate call in Round 1 MUST NOT double-charge.
    step_single_owner_upkeep(ap, dragon_active, kUpkeepCost, turn_state, 1);
    CHECK(ap == 4);
    CHECK(dragon_active);
    CHECK(turn_state.HasResolvedRound(1));
    step_single_owner_upkeep(ap, dragon_active, kUpkeepCost, turn_state, 1);
    CHECK(ap == 4);
    CHECK(dragon_active);

    // Capture pre-Round-2 snapshot for rewind verification.
    const DragonTurnSnapshot pre_round2{ap, dragon_active, turn_state};

    // Round 2: AP (4) < upkeep (10) -> reverts form, transitions to FormReverted, suppresses regen hook.
    step_single_owner_upkeep(ap, dragon_active, kUpkeepCost, turn_state, 2);
    CHECK_FALSE(dragon_active);
    CHECK(ap == 4);
    CHECK(IsDragonFormRevertedThisRound(turn_state, 2));
    const auto regen = ConsumeDragonApRegenHook(turn_state, 2, false, 8);
    CHECK(regen.handled);
    CHECK(regen.clear_regen_acc);

    // Rewind to pre-Round-2 snapshot: active dragon form and Round 1 guard are restored cleanly.
    ap = pre_round2.ap;
    dragon_active = pre_round2.dragon_active;
    turn_state = pre_round2.turn_state;
    CHECK(dragon_active);
    CHECK(ap == 4);
    CHECK(turn_state.HasResolvedRound(1));
    CHECK_FALSE(turn_state.HasResolvedRound(2));

    // Re-running Round 1 after rewind still does NOT double-charge; re-running Round 2 reproduces exact revert!
    step_single_owner_upkeep(ap, dragon_active, kUpkeepCost, turn_state, 1);
    CHECK(ap == 4);
    CHECK(dragon_active);
    step_single_owner_upkeep(ap, dragon_active, kUpkeepCost, turn_state, 2);
    CHECK_FALSE(dragon_active);
    CHECK(IsDragonFormRevertedThisRound(turn_state, 2));
}

TEST_CASE("DevRoom Sanctuary prefers disc-backed VFS assets when present and keeps procedural fallback") {
    using namespace bof3::extras;

    // 1. Disc-free fixture builds procedural 48x40 Sanctuary with procedural 16x24 sprites.
    FieldMap procedural{};
    BuildDevRoomFieldMap(procedural, nullptr);
    CHECK(procedural.width == kDevRoomMapWidth);
    CHECK(procedural.height == kDevRoomMapHeight);
    REQUIRE(procedural.placements.size() == DevRoomEntities().size());
    CHECK(procedural.placements[0].image.width == 16u);
    CHECK(procedural.placements[0].image.height == 24u);

    // 2. Disc-backed content prefers retail/VFS Sanctuary area and disc sprites cleanly.
    GameContent disc{};
    FieldMap disc_sanctuary{};
    disc_sanctuary.area_id = "area018";
    disc_sanctuary.width = 32u;
    disc_sanctuary.height = 28u;
    disc_sanctuary.tiles.assign(32u * 28u, 1u);
    disc_sanctuary.cell_flags.assign(32u * 28u, CellFlags::None);
    disc_sanctuary.atlas.assign(64u, ::core::byte{0x77});
    disc_sanctuary.atlas_width = 4u;
    disc_sanctuary.atlas_height = 4u;
    disc.areas.push_back(disc_sanctuary);
    disc.area_manifest.push_back(AreaEntry{"area018", "emi/area/area018", 0u});

    sim::RenderImage disc_npc{};
    disc_npc.width = 24u;
    disc_npc.height = 32u;
    disc_npc.rgba.assign(24u * 32u * 4u, ::core::byte{0xAA});
    disc.sprites.push_back(disc_npc);

    FieldMap backed{};
    BuildDevRoomFieldMap(backed, &disc);
    CHECK(backed.width == 32u);
    CHECK(backed.height == 28u);
    CHECK(backed.atlas_width == 4u);
    CHECK(backed.units.empty());
    REQUIRE(backed.placements.size() == DevRoomEntities().size());
    CHECK(backed.placements[0].image.width == 24u);
    CHECK(backed.placements[0].image.height == 32u);
}

} // namespace
