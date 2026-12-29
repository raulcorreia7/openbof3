#include <bof3/assets/schema/types.hpp>
#include <bof3/extras/dev_room.hpp>
#include <bof3/extras/gameplay_fixes.hpp>
#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/battle/battle_roster.hpp>
#include <bof3/systems/battle/bmagic_rules.hpp>
#include <bof3/systems/battle/boss_rules.hpp>
#include <bof3/systems/battle/combat_formulas.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/battle/command_ring.hpp>
#include <bof3/systems/battle/damage.hpp>
#include <bof3/systems/battle/damage_numbers_policy.hpp>
#include <bof3/systems/battle/encounter_pacing.hpp>
#include <bof3/systems/battle/enemy_action_director.hpp>
#include <bof3/systems/battle/flow.hpp>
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
#include <doctest/doctest.h>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace {

using namespace bof3;

struct FlowMember {
    u32 action_flags{}, damage_flags{};
    u16 status{}, hp{70}, max_hp{100}, ap{30}, max_ap{50};
    u8 willpower{10}, character_id{}, character_index{}, header_mode{};
    bool in_use{true};
};

struct FlowBoundary {
    u8 phase_step{}, phase_substep{1}, ui_step{}, ui_mode{}, panel_mode{}, selection{},
        party_count{BattleSelection::kPartySlots};
    u8 options{}, result{}, event_flags{}, encounter{}, action_lock{}, area_draw_flags{}, bank_layout{};
    u8 emi_ready{1}, pad_pressed{}, window_idle{1}, snd_bgm_id{0xFF}, emi_stream_flags{0x20}, phase_mode{};
    u16 entry_substep{};
    u32 emi_reads{}, pad_reads{}, forms_cleared{}, effects_allocated{}, end_hooks{};
    u8 last_effect_id{}, last_bgm_action{}, last_bgm_flags{};
    std::array<FlowMember, BattleSelection::kPartySlots> members{};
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
        return i >= members.size() || !members[i].in_use || (members[i].status & 0x4000u) != 0u;
    }
    bool DragonFormAction(u64 i) const noexcept { return i < members.size() && (members[i].action_flags & 3u) != 0u; }
    bool FormEffectPlaying(u64 i) const noexcept {
        return i < members.size() && (members[i].damage_flags & (1u << 13)) != 0u;
    }
    bool MemberInUse(u64 i) const noexcept { return i < members.size() && members[i].in_use; }
    u16 MemberStatus(u64 i) const noexcept { return i < members.size() ? members[i].status : 0u; }
    u64 CharacterId(u64 i) const noexcept { return i < members.size() ? members[i].character_id : 0u; }
    u32 SavedFatigue(u64 i) const noexcept { return i < members.size() ? fatigue[members[i].character_index] : 0u; }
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
    void RestoreBgm(u8 a, u8 f) noexcept {
        last_bgm_action = a;
        last_bgm_flags = f;
        emi_stream_flags |= f;
    }
    void ClearEnemyBattlers() noexcept {}
    void ClearEffectSlots() noexcept {}
    void RecoverKoMember(u64 i, u32, u32, u32 f) noexcept { fatigue[members[i].character_index] = static_cast<u8>(f); }
    void CopyCharactersToMembers() noexcept {}
};

TEST_CASE("BattleDamage, modifiers, EncounterPacing, BattleFlow, and BattleRoster") {
    constexpr std::array<u8, 12> kDiv{10, 11, 12, 13, 14, 15, 16, 18, 20, 0, 0, 0};
    CHECK((BattleScaleDamage({0, 256, 0, 0, 0}) == 0 && BattleScaleDamage({100, 256, 0, 0, 0}) == 80 &&
           BattleScaleDamage({100, 256, kBattleElementFire | kBattleElementHoly, 150, 300}) == 360 &&
           BattleScaleDamage({3, 256, 0, 0, 0}) == 2 && BattleBaseDamage({50, 20, false, 1}) == 31 &&
           BattleBaseDamage({10, 20, true, 1}) == 11 &&
           BattlePartyBaseDamage({100, 40, 30, false, 10, kDiv, 0, 0}) == 72 &&
           BattlePartyBaseDamage({100, 40, 0x1001E, true, 10, kDiv, 0, 1}) == 103));
    CHECK(
        (BattlePartyHitLands({50, 51}) && !BattlePartyHitLands({50, 50}) && BattleEnemyHitLands({50, 49}) &&
         !BattleEnemyHitLands({50, 50}) && BattleEvadeRoll(2) && !BattleEvadeRoll(0) &&
         BattleFamilyDamage({10, true, true, true, true}) == 40 && !BattleStatusBlocksHit(kBattleStatusBlind) &&
         BattleStatusBlocksHit(kBattleStatusParalyzed) && BattleStatusBlockedDamage({0, kBattleStatusParalyzed}) == 1 &&
         BattleStatusMinimumDamage({0, kBattleStatusSleeping}) == 1 && BattleSpreadDamage({3, 70}) == 2 &&
         BattleCriticalDamage({40, 5}) == 85 && BattleFormationDamage(100) == 75 && BattlePoisonReduction(100) == 75 &&
         BattleImmuneDamage({100, true}) == 0 && BattleCriticalMinimumDamage({0, true}) == 1));

    static_assert(std::is_trivially_copyable_v<CombatDamageModifier> &&
                  std::is_trivially_copyable_v<EncounterDistanceModifier>);
    CombatFormulas cf{};
    REQUIRE(cf.Valid());
    CHECK(cf.normal_damage_modifier.Modulate(37) == 37);
    struct Bonus {
        i32 d{12};
        u32 c{};
    } bonus{};
    cf.normal_damage_modifier.context.owner = &bonus;
    cf.normal_damage_modifier.callbacks.final_damage = [](CombatDamageModifier::Context c, i32 d) noexcept {
        auto& b = *static_cast<Bonus*>(c.owner);
        ++b.c;
        return d + b.d;
    };
    CHECK((cf.normal_damage_modifier.Modulate(25) == 37 && bonus.c == 1u));

    EncounterPacing pace{};
    REQUIRE(pace.Valid());
    CHECK(pace.FinalDistance(100000, false) == 70000);
    u32 calls = 0u;
    pace.distance_modifier.context.owner = &calls;
    pace.distance_modifier.callbacks.field_distance = [](EncounterDistanceModifier::Context c, u32 d, bool) noexcept {
        ++*static_cast<u32*>(c.owner);
        return d > std::numeric_limits<u32>::max() / 2u ? std::numeric_limits<u32>::max() : d * 2u;
    };
    CHECK(pace.FinalDistance(100000, false) == 140000);
    pace.percent = 0;
    CHECK((pace.FinalDistance(100000, true) == 0 && calls == 1u));

    // BattleFlow.
    BattleFlow pol{};
    REQUIRE(pol.Valid());
    FlowBoundary b{};
    b.members[0].action_flags = 1u;
    b.members[0].character_id = 4u;
    pol.FormEndSpawn(b);
    CHECK((b.effects_allocated == 1u && b.last_effect_id == 11u && b.forms_cleared == 0u));
    b.members[1].action_flags = 2u;
    b.members[1].character_id = 1u;
    pol.FormEndSpawn(b);
    CHECK((b.last_effect_id == 12u && b.forms_cleared == 1u));
    b = {};
    b.emi_ready = 0u;
    b.pad_pressed = 1u;
    b.phase_substep = 4u;
    pol.ResultVictoryWait(b);
    CHECK((b.phase_substep == 4u && b.emi_reads == 1u && b.pad_reads == 0u));
    b = {};
    b.snd_bgm_id = 0xFFu;
    pol.ReloadMusicBank(b);
    CHECK((b.result & BattleFlow::kResultNoBgm) != 0u);
    b = {};
    b.snd_bgm_id = 7u;
    b.result = BattleFlow::kResultMusicFlag;
    pol.ReloadMusicBank(b);
    CHECK((b.last_bgm_action == 7u && b.last_bgm_flags == 0x60u));
    b = {};
    b.party_count = 2u;
    b.members[0].status = b.members[1].status = BattleFlow::kStatusKo;
    b.members[1].character_index = 1u;
    b.fatigue[0] = 4u;
    b.fatigue[1] = 7u;
    pol.WriteBackParty(b);
    CHECK((b.fatigue[0] == 5u && b.fatigue[1] == 7u && b.entry_substep == 1u));
    pol.form_effect = nullptr;
    CHECK_FALSE(pol.Valid());

    // BattleRoster generational lifecycle.
    battle::BattleRoster roster{};
    battle::BattleActor ally{};
    battle::BattleActor foe{};
    ally.combatant.is_ally = true;
    ally.vitals.hp = 50;
    foe.combatant.is_ally = false;
    foe.vitals.hp = 0;
    const BattlerId ida = roster.CreateActor(ally);
    const BattlerId idf = roster.CreateActor(foe);
    CHECK((roster.Contains(ida) && roster.Size() == 2u && roster.LivingAllies().size() == 1u &&
           roster.LivingEnemies().empty()));
    REQUIRE(roster.DestroyActor(idf));
    CHECK((!roster.Contains(idf) && roster.Find(idf) == nullptr && roster.CreateActor(foe) != idf));
    roster.Clear();
    CHECK(roster.Empty());
}

TEST_CASE("BattleSelection, TurnVitals, TurnOrder, StatusFade, RoundEnd, TurnQueue, Rewards, DamageNumbers, BMagic, "
          "BossRules") {
    BattleSelection sel{};
    REQUIRE(sel.Valid());
    std::array<BattleSelection::Combatant, BattleSelection::kPartySlots> party{
        {{true, 0, 0, 10}, {true, 1u << 14, 0, 30}, {true, 0, 0, 20}}};
    std::array<BattleSelection::Combatant, 8> enemies{};
    enemies[1] = enemies[4] = {true, 0, 0, 5};
    const BattleSelection::State st{party, enemies, 0, 0, false};
    CHECK((sel.blocked(st, 1u) && !sel.blocked(st, 2u) && sel.target_next(st, 1u, sel) == 2u &&
           sel.target_prev(st, 1u, sel) == 0u && sel.target_next(st, 3u, sel) == 4u &&
           sel.target_prev(st, 3u, sel) == 7u));
    std::array<u8, party.size()> ord{};
    CHECK((sel.build_command_order(st, ord, sel) == 2u && ord[0] == 2u && ord[1] == 0u &&
           ord[2] == BattleSelection::kNone));
    party[2].status = 1u << 5;
    const auto nxt = sel.next_command_member(st, ord, 0u, 0u);
    CHECK((nxt.member == 0u && nxt.count == 1u && !nxt.finished));
    const BattleSelection::State surp{party, enemies, 2u, 0, false};
    CHECK((!sel.can_command(surp, 0u) && sel.can_command(surp, 4u)));

    BattleTurnVitals vit{};
    REQUIRE(vit.Valid());
    const auto ko = vit.apply_party_hp({10, 100, 10, 0u, 3u});
    CHECK((ko.lethal && ko.status == BattleTurnVitals::kStatusKo && ko.cue == BattleTurnVitals::Cue::PartyKo &&
           ko.queue_hp && ko.queue_ap));
    const auto wh = vit.apply_party_hp({1000000, 2000000, -500, 0u, 1u});
    CHECK((!wh.lethal && wh.remaining == 1000500 && vit.cap_hp(wh.remaining, 1000000) == 1000000));
    CHECK((vit.apply_enemy_hp({50, 100, -25, 0u, 0u}).remaining == 75));
    const auto paid = vit.pay_command({0, 1, BattleTurnVitals::kCommandAbility});
    CHECK((paid.deducted && paid.ap == -1 && paid.command_type == BattleTurnVitals::kCommandExamine &&
           !vit.pay_command({123, 7, 1u}).deducted));

    TurnOrder to{};
    REQUIRE(to.Valid());
    constexpr std::array<u8, 12> kThr{0x10, 0x24, 0x40, 0x63, 0x63, 0x63, 0x08, 0x10, 0x20, 0x30, 0x63, 0x63};
    CHECK((!to.able(TurnOrder::Side::Party, true, 1u << 11) && to.able(TurnOrder::Side::Enemy, true, 1u << 11) &&
           !to.able(TurnOrder::Side::Enemy, true, 1u << 14) && to.threshold(35, 0, kThr) == 1 &&
           to.threshold(36, 0, kThr) == 2 && to.threshold(99, 1, kThr) == 5 && to.party_speed({10, 0x7D, 4, 0}) == 15 &&
           to.party_speed({10, 0x64, 5, 0}) == 11 && to.enemy_speed({2, -4}) == -2));
    constexpr auto kSpds = std::to_array<u16>({10, 20, 30});
    const auto pre = to.preemptive_thresholds(kSpds);
    CHECK((pre.average == 20 && pre.maximum == 30));
    to.sort_ranks = TurnOrder::InitiativeOrder;
    constexpr i64 kFast = 1LL << 45;
    auto ranks = std::to_array<TurnOrder::Rank>({{kFast, 90000}, {-kFast, 3}, {kFast, 70000}});
    to.sort_ranks(ranks);
    CHECK((ranks[0].index == 70000 && ranks[1].index == 90000 && ranks[2].value == -kFast));

    StatusFade sf{};
    REQUIRE(sf.Valid());
    const auto pois = sf.StartStatus(0x80u);
    CHECK((pois.active && pois.palette.red == -6 && pois.palette.green == -10 && !sf.ChancePasses(0u, 0) &&
           sf.ChancePasses(1u, 50) && !sf.ChancePasses(1u, 51) && sf.RecoveryPasses(5u, 8750) &&
           !sf.RecoveryPasses(5u, 8751)));
    CHECK((sf.StartFlash().count == 2u && sf.RaiseFlash(0u, 16).advance && sf.LowerFlash(0u, 8).finished &&
           sf.RaiseFade(0xFEu).finished && !sf.RaiseFade(0xFFu).finished && sf.StepEffectCountdown(1u).finished &&
           sf.StepEffectCountdown(0u).count == 0xFFu));

    RoundEnd re{};
    REQUIRE(re.Valid());
    CHECK((re.poison_followup().target_flags == 17u &&
           re.recover_status(0xFFFFu, 7u, RoundEnd::kStatusPoisoned, true).recovered &&
           re.recovery_message(1u, 0x26u, 0x25u).single));
    RoundEnd::PartyTurnInput pin{.formation = 5u,
                                 .character_id = 6u,
                                 .armor = 31u,
                                 .accessory_first = 22u,
                                 .accessory_second = 23u,
                                 .status = 1u,
                                 .max_hp = 100u};
    CHECK(re.party_turn(pin).hp_change == -59);
    RoundEnd::PartyTurnInput spear{.weapon = 82u, .hp = 4u, .max_hp = 100u};
    CHECK(re.party_turn(spear).hp_change == 3);
    RoundEnd::PartyTurnInput wide{.character_id = 6u, .status = 1u, .max_hp = 10000000000LL};
    CHECK((re.party_turn(wide).hp_change == -5500000000LL && re.enemy_turn({1u, 100u}).hp_change == -50 &&
           re.turn_followup(5, 2).target_flags == 51u));

    TurnQueue tq{};
    REQUIRE(tq.Valid());
    CHECK((tq.cancel({true, 1u, true, true}).clear_ability_alt_pose &&
           !tq.cancel({false, 1u, true, true}).clear_ability_alt_pose));
    std::array<std::optional<usize>, 4> qord{{1u, 2u, 1u, std::nullopt}};
    tq.clear_turn(TurnQueue::Slots::Over(qord), 1u);
    const auto ins = tq.insert_first(2u, 301u, TurnQueue::Slots::Over(qord));
    CHECK((!qord[0].has_value() && !qord[2].has_value() && ins.stored && ins.cursor == 1u && qord[1] == 301u));
    std::vector<TurnQueue::ReprisalField> reads;
    const TurnQueue::ReprisalInput::Source rsrc{
        &reads, [](const void* c, TurnQueue::ReprisalField f) noexcept -> usize {
            static_cast<std::vector<TurnQueue::ReprisalField>*>(const_cast<void*>(c))->push_back(f);
            return f == TurnQueue::ReprisalField::Pending ? 1u : 0u;
        }};
    TurnQueue::ReprisalInput rin{};
    rin.source = &rsrc;
    CHECK_FALSE(tq.can_party_reprisal(
        rin, {[]() noexcept {}, [](usize ch, usize) noexcept { return ch; }, []() noexcept { return 100; }}));
    CHECK(reads == std::vector<TurnQueue::ReprisalField>{TurnQueue::ReprisalField::Pending});

    const BattleRewards rew{};
    REQUIRE(rew.Valid());
    constexpr i64 kW = i64{1} << 40;
    CHECK((rew.exp_recipient({false, 0u}) && !rew.exp_recipient({false, BattleRewards::kActionSelectExcluded}) &&
           !rew.exp_recipient({true, 0u}) && rew.exp_fits({kW, 5, std::nullopt}) && !rew.exp_fits({kW - 1, 1, kW}) &&
           rew.exp_clamped({kW - 1, 2, kW}) == kW && !rew.exp_fits({0, 0, std::numeric_limits<i64>::min()})));
    constexpr auto kSlots = std::to_array<u64>({5u, 300u, 70000u});
    const std::array<BattleRewards::EnemyCandidate, 4> foes{
        {{70000, 100, 300u, false}, {70001, 50, 400u, false}, {70001, 50, 500u, false}, {90000, 1, 70000u, true}}};
    CHECK((rew.character_slot(2u, kSlots) == 70000u && rew.wrap_target({10, 3, 2}) == 10 &&
           rew.wrap_target({10, 3, 11}) == 3 && rew.pick_top_level_enemy(foes) == 500u));

    const DamageNumbers dn{};
    REQUIRE(dn.Valid());
    const auto dnst = dn.start({0x0123u, 0xF000u, -4, -16, false, 100, 0});
    CHECK((dnst.x == 0x011F && dnst.y == -4112 && dnst.timer == 2 && dn.hold({0, 2}).advance &&
           dn.rise({0x00100000, -5, 0, 255}).anchor_y == 20 &&
           dn.bounce({0x000A0000, 0x00050000, 0, 5, 0x8000, -0x60000, 3}).advance && dn.end({0}).finish &&
           dn.view({0, 3, 100, 50, 3, 1234}).x == 88 && dn.view({1, 3, 100, 50, 3, 0}).label == 2 &&
           dn.view({4, 3, 100, 50, 3, 0}).kind == DamageNumbers::DrawKind::None &&
           dn.rolling_glyph({9, 2, 200, -5, 200}).x == 172 && dn.rolling_advance(9) == 0));

    struct Slot {
        u8 flags{};
        u8 pad[11]{};
    };
    auto pool = std::array{Slot{}, Slot{}, Slot{}};
    CHECK((BMagicRules::AllocFreeSlot(&pool[0].flags, sizeof(Slot), pool.size()) == 0u &&
           BMagicRules::AllocFreeSlot(&pool[0].flags, sizeof(Slot), pool.size()) == 1u &&
           BMagicRules::AllocFreeSlot(&pool[0].flags, sizeof(Slot), pool.size()) == 2u &&
           BMagicRules::AllocFreeSlot(&pool[0].flags, sizeof(Slot), pool.size()) == BMagicRules::kNoSlot));
    u8 cnt = 1u;
    u8 mode = 2u;
    const auto fade = BMagicRules::StepPaletteFade(BMagicPaletteFadeDirection::Brighten, cnt, mode);
    CHECK((fade.delta == 1 && fade.finished && mode == 3u && BMagicRules::ShouldFinishOnZeroTick(0u, 0u)));

    CHECK((BossRules::EnemySpec(18u).scripts.size() == 36u && BossRules::EnemySpec(18u).sound_ids.size() == 12u &&
           !BossRules::EnemySpec(0u).parameterized && BossRules::EncounterSpec(22u).parameterized_hooks &&
           !BossRules::EncounterSpec(16u).parameterized_hooks &&
           BossRules::EnemySpec(28u, 3u).sound_ids[0] == 0x0600u && BossRules::EnemySpec(44u).own_mode &&
           BossRules::EncounterSpec(38u).center_camera_on_enemy7));
    auto timer = BossRules::EvaluateMineCollapse(7, 1, 0, 0, 0).timer;
    CHECK(BossRules::EvaluateMineCollapse(6, 1, 1, timer, 1).phase == MineCollapsePhase::Wait);
    for (u32 f = 1; f <= 60; ++f) timer = BossRules::EvaluateMineCollapse(7, 1, 1, timer, 1).timer;
    CHECK((BossRules::EvaluateMineCollapse(6, 1, 1, timer, 2).phase == MineCollapsePhase::Drop &&
           BossRules::EvaluateEnding(22u, 0u, 0u).bgm_id == 0x6Au &&
           BossRules::EvaluateEnding(30u, BossRules::kBattleResultVictory, 7u).script_var0 == 8u));
}

TEST_CASE("Injected CombatFormulas and all 9 battle GameplayFixes classic vs fixed parity") {
    using namespace bof3::battle;
    using namespace bof3::extras;

    CombatFormulas custom{};
    custom.damage.base_damage = [](const BattleBaseDamageInput&) noexcept -> i32 { return 77; };
    custom.damage.scale_damage = [](const BattleScaleDamageInput& in) noexcept -> i32 { return in.damage; };
    custom.normal_damage_modifier.callbacks.final_damage = [](CombatDamageModifier::Context, i32 d) noexcept {
        return d + 23;
    };
    custom.poison_damage = [](i64) noexcept -> i64 { return 42; };
    custom.escape_bonuses = {20u, 30u, 35u, 40u};
    custom.rewards.exp_added = [](BattleRewards::ExpValue in) noexcept -> i64 { return in.current + in.gain * 2; };
    custom.turns.party_speed = [](TurnOrder::PartyInput in) noexcept -> i16 {
        return static_cast<i16>(in.agility + 500);
    };
    custom.extra_turn = [](i32 agi, i32 avg, i32) noexcept -> bool { return agi > avg; };
    REQUIRE(custom.Valid());

    CombatResolver cres{custom};
    sim::DeterministicRng rng{12345u, sim::RngMode::Original};
    party::ResolvedAttributes atk{.level = 10, .max_hp = 100, .power = 20, .agility = 12, .accuracy = 100.0};
    party::ResolvedAttributes def{.level = 10, .max_hp = 100, .defense = 50, .agility = 12};
    bool crit = false;
    CHECK(cres.RollPhysicalDamage(atk, def, 0u, 0u, false, false, FormationId::Normal, false, {}, {}, {}, rng, crit) >=
          100);

    BattleRoster r{};
    BattleActor a{};
    BattleActor f{};
    a.combatant = {.slot = 0u, .is_ally = true};
    a.vitals = {.hp = 100, .ap = 20};
    a.stats = atk;
    f.combatant = {.slot = 0u, .is_ally = false};
    f.vitals = {.hp = 100, .ap = 10};
    f.stats = def;
    const BattlerId aid = r.CreateActor(a);
    const BattlerId fid = r.CreateActor(f);
    const std::array<BattlerId, 1> allies{aid};
    const std::array<BattlerId, 1> enemies{fid};
    CHECK((CombatResolver::ApplyPoisonTick(r, aid, cres.Formulas()) == 42 && r.Find(aid)->vitals.hp == 58));
    CHECK(CombatResolver::AttemptEscape(r, allies, enemies, 1u, false, false, {}, rng, &cres.Formulas()).chance == 60u);
    Enemy foe_e{};
    foe_e.xp = 30;
    foe_e.money = 10;
    CHECK(cres.AwardVictory(r, std::span<const Enemy>(&foe_e, 1u), allies, {}, rng).total_xp == 60);

    TurnScheduler tsched{custom};
    tsched.BuildRoundOrder(
        std::array<RoundCombatantInput, 2>{
            {{.actor = aid, .is_ally = true, .alive = true, .level = 10, .agility = 15},
             {.actor = fid, .is_ally = false, .alive = true, .level = 10, .agility = 12}}},
        {.ex_turn_enabled = true}, rng);
    CHECK((tsched.Queue().size() == 3u && tsched.Queue()[0].initiative == 515 && tsched.Queue()[1].extra_turn));

    // GameplayFixes toggles.
    const GameplayFixes classic = GameplayFixes::Classic();
    const GameplayFixes fixed = GameplayFixes::AllEnabled();
    CombatResolver resolver{};
    const PendingTurnItemRollback pend{
        .reserved_count = 1u, .swapped_equip_mid_turn = true, .pre_swap_equip_id = 10u, .post_swap_equip_id = 25u};
    CHECK((CancelQueuedTurnItem(pend, classic.fix_item_rollback).active_equip_id == 10u &&
           CancelQueuedTurnItem(pend, fixed.fix_item_rollback).active_equip_id == 25u));

    ElementalAffinity absorb{};
    absorb.resistance.fill(2u);
    absorb.resistance[0] = 7u;
    sim::DeterministicRng mr1{77u, sim::RngMode::Original};
    sim::DeterministicRng mr2{77u, sim::RngMode::Original};
    CHECK((CombatResolver::RollMagicDamage(1, 0, 500, kBattleElementFire, &absorb, FormationId::Normal, false, false,
                                           false, {.fixes = &classic}, mr1) == 0 &&
           CombatResolver::RollMagicDamage(1, 0, 500, kBattleElementFire, &absorb, FormationId::Normal, false, false,
                                           false, {.fixes = &fixed}, mr2) == -1));

    CHECK((BattleEscapeChance(0, 3u, false) == 40u && BattleEscapeChance(0, 2u, false) == 48u));

    party::ResolvedAttributes low_atk{.level = 1, .max_hp = 50, .power = 2, .crit_rate = 100.0};
    party::ResolvedAttributes hi_def{.level = 1, .max_hp = 50, .defense = 500};
    bool cc = false;
    bool cf2 = false;
    sim::DeterministicRng cr1{99u, sim::RngMode::Original};
    sim::DeterministicRng cr2{99u, sim::RngMode::Original};
    const i64 dc = resolver.RollPhysicalDamage(low_atk, hi_def, 0u, 0u, false, false, FormationId::Normal, false, {},
                                               {}, {.fixes = &classic}, cr1, cc);
    const i64 df = resolver.RollPhysicalDamage(low_atk, hi_def, 0u, 0u, false, false, FormationId::Normal, false, {},
                                               {}, {.fixes = &fixed}, cr2, cf2);
    CHECK((cc && cf2 && df >= dc && df >= 2));

    CHECK((TurnScheduler::QualifiesForExTurn(20, 10, 11) && !TurnScheduler::QualifiesForExTurnExact(20, 21, 2, 11) &&
           TurnScheduler::QualifiesForExTurnExact(21, 21, 2, 11)));

    party::ResolvedAttributes fatk{.level = 20, .max_hp = 200, .power = 100};
    party::ResolvedAttributes pdef{.level = 20, .max_hp = 200, .defense = 20};
    CombatFlags ff{.power_boost = true, .focus_counter = 1u};
    bool fc1 = false;
    bool fc2 = false;
    sim::DeterministicRng fr1{55u, sim::RngMode::Original};
    sim::DeterministicRng fr2{55u, sim::RngMode::Original};
    CHECK(resolver.RollPhysicalDamage(fatk, pdef, 20u, 0u, false, false, FormationId::Normal, true, ff, {},
                                      {.fixes = &fixed}, fr2, fc2) >
          resolver.RollPhysicalDamage(fatk, pdef, 20u, 0u, false, false, FormationId::Normal, true, ff, {},
                                      {.fixes = &classic}, fr1, fc1) *
              2);

    constexpr std::array<u8, 9> kDivs{10, 11, 12, 13, 14, 15, 16, 18, 20};
    CHECK((BattlePartyBaseDamage({20, 80, 80u, false, 50, kDivs, 0, 0, false}) == 10 &&
           BattlePartyBaseDamage({20, 80, 80u, false, 50, kDivs, 0, 0, true}) == 5));

    TurnScheduler exs{};
    const std::array<RoundCombatantInput, 2> fast_pair{
        {{.actor = aid, .is_ally = true, .alive = true, .level = 10, .agility = 10},
         {.actor = fid, .is_ally = false, .alive = true, .level = 10, .agility = 30}}};
    sim::DeterministicRng exr{101u, sim::RngMode::Original};
    exs.BuildRoundOrder(fast_pair, {.ex_turn_enabled = true, .fix_enemy_ex_turns = false, .separate_ex_round = true},
                        exr);
    CHECK(exs.ExRoundQueue().empty());
    exs.BuildRoundOrder(fast_pair, {.ex_turn_enabled = true, .fix_enemy_ex_turns = true, .separate_ex_round = true},
                        exr);
    CHECK((exs.ExRoundQueue().size() == 1u && exs.ExRoundQueue()[0].actor == fid));

    exs.Prioritize(aid);
    REQUIRE(exs.NextTurn());
    CHECK(exs.NextTurn()->actor == aid);
    while (exs.HasRemainingTurns()) {
        exs.MarkPrepared();
        REQUIRE(exs.PopNextTurn().has_value());
        CHECK_FALSE(exs.TurnPrepared());
    }
    REQUIRE(exs.NextTurn());
    CHECK(exs.NextTurn()->extra_turn);
    CHECK(exs.PopNextExTurn()->actor == fid);
    CHECK_FALSE(exs.NextTurn());
    exs.Reset(false, true);
    exs.BuildRoundOrder(fast_pair, {.ex_turn_enabled = false}, exr);
    CHECK((exs.Queue().size() == 1u && exs.NextTurn()->actor == fid));
    exs.BuildRoundOrder(fast_pair, {.ex_turn_enabled = false}, exr);
    CHECK(exs.Queue().size() == fast_pair.size());
    exs.Reset(true, false);
    exs.BuildRoundOrder(fast_pair, {.ex_turn_enabled = false}, exr);
    CHECK((exs.Preemptive() && exs.Queue().size() == 1u && exs.NextTurn()->actor == aid));

    const auto dc_up = RoundEnd::StepDragonUpkeepAndRegen(2, 50, 5, 5, classic.fix_dragon_upkeep_order);
    const auto df_up = RoundEnd::StepDragonUpkeepAndRegen(2, 50, 5, 5, fixed.fix_dragon_upkeep_order);
    CHECK((!dc_up.dragon_reverted && dc_up.ap_after == 2 && df_up.dragon_reverted && df_up.ap_after == 7));
}

TEST_CASE("Wide initiative and damage preserve stat differences beyond the classic field widths") {
    using namespace bof3::battle;
    constexpr i64 kSpeed = i64{1} << 40;
    constexpr i64 kMaximum = std::numeric_limits<i64>::max();
    CHECK(TurnScheduler::QualifiesForExTurn(2 * kSpeed, kSpeed, kSpeed));
    CHECK_FALSE(TurnScheduler::QualifiesForExTurn(2 * kSpeed - 1, kSpeed, kSpeed));
    CHECK(TurnScheduler::QualifiesForExTurnExact(kMaximum, kMaximum, 2, kMaximum));
    CHECK_FALSE(TurnScheduler::QualifiesForExTurnExact(kMaximum - 1, kMaximum, 2, 1));
    CHECK_FALSE(TurnScheduler::QualifiesForExTurnExact(18, 21, 2, 11, sim::RngMode::Lucky));
    CHECK(TurnScheduler::QualifiesForExTurnExact(19, 21, 2, 11, sim::RngMode::Lucky));
    CHECK(CombatResolver::DivideExperienceAmongSurvivors(kMaximum, 2u) == kMaximum / 2 + 1);
    sim::DeterministicRng rng{34u, sim::RngMode::Original};
    TurnScheduler scheduler{};
    const std::array inputs{RoundCombatantInput{.agility = kSpeed, .command_kind = ActionKind::Item}};
    scheduler.BuildRoundOrder(inputs, {}, rng);
    REQUIRE(scheduler.Queue().size() == 1u);
    CHECK(scheduler.Queue().front().initiative == kSpeed + 1);
    CombatResolver resolver{};
    bool critical = false;
    const party::ResolvedAttributes attacker{.power = kSpeed, .crit_rate = 0.0};
    const party::ResolvedAttributes defender{.defense = kSpeed};
    CHECK(resolver.RollPhysicalDamage(attacker, defender, 0u, 0u, false, false, FormationId::Normal, false, {}, {},
                                      {.vanilla_caps = false}, rng, critical) == 1);
    CHECK_FALSE(critical);
}

TEST_CASE("Fusion uses the selected genes and releases the party when the form falls") {
    using namespace bof3::battle;
    BattleRoster roster{};
    const auto caster = roster.CreateActor();
    const auto partner = roster.CreateActor();
    const auto other = roster.CreateActor();
    roster.Find(caster)->vitals.hp = 42;
    roster.Find(partner)->identity.character_id = kCharacterIdPeco;
    roster.Find(other)->identity.character_id = 1u;
    const std::array allies{caster, partner, other};
    party::DragonCatalog catalog{};
    CombatOptions options{.dragon_catalog = &catalog,
                          .dragon_genes = {party::GeneId::Fusion, party::GeneId::Empty, party::GeneId::Empty}};
    sim::DeterministicRng rng{12u, sim::RngMode::Original};
    CombatResolver resolver{};
    const auto cost = catalog.Gene(party::GeneId::Fusion).ap_cost;
    roster.Find(caster)->vitals.ap = cost;
    roster.Find(caster)->ailments.mask = kBattleStatusSilenced;
    CHECK(resolver
              .ResolveAction(roster, nullptr, caster, {.kind = ActionKind::Dragon, .action_id = kAbilityAccession},
                             allies, {}, FormationId::Normal, 0u, false, options, rng)
              .silenced_blocked);
    CHECK(roster.Find(caster)->vitals.ap == cost);
    roster.Find(caster)->ailments.mask = 0u;
    REQUIRE(resolver
                .ResolveAction(roster, nullptr, caster, {.kind = ActionKind::Dragon}, allies, {}, FormationId::Normal,
                               0u, false, options, rng)
                .dragon_transformed);
    CHECK(roster.Find(caster)->active_dragon.form == party::DragonSpliceId::FusionPecoA);
    CHECK(roster.Find(caster)->vitals.ap == 0);
    CHECK(roster.Find(caster)->active_dragon.ap_per_turn == (cost + 1u) / 2u);
    CHECK(roster.Find(partner)->flags.fused_into_dragon);
    CHECK_FALSE(resolver
                    .ResolveAction(roster, nullptr, partner, {.kind = ActionKind::Defend}, allies, {},
                                   FormationId::Normal, 0u, false, options, rng)
                    .executed);
    bool fainted = false;
    CombatResolver::ApplyDamageAndEvents(roster, other, caster, roster.Find(caster)->vitals.hp, false, false, nullptr,
                                         fainted);
    CHECK_FALSE(fainted);
    CHECK(roster.Find(caster)->vitals.hp == 42);
    CHECK_FALSE(roster.Find(other)->flags.fused_into_dragon);
    CHECK_FALSE(roster.Find(partner)->flags.fused_into_dragon);
}

TEST_CASE("Escaped enemies and stolen items are excluded from victory rewards by encounter slot") {
    using namespace bof3::battle;
    BattleRoster roster{};
    const auto ally = roster.CreateActor();
    const auto fled = roster.CreateActor();
    const auto fallen = roster.CreateActor();
    roster.Find(fled)->combatant = {.slot = 0u, .enemy_id = 9u, .is_ally = false, .escaped = true};
    roster.Find(fallen)->combatant = {.slot = 1u, .enemy_id = 9u, .is_ally = false};
    roster.Find(fallen)->flags.stolen = true;
    roster.Find(fallen)->vitals.hp = 0;
    const Enemy enemy{.name = "Scout",
                      .id = 9u,
                      .xp = 7,
                      .money = 2,
                      .drop = {.id = 4u, .rate = 7u},
                      .steal = {.id = 8u, .rate = 7u}};
    sim::DeterministicRng rng{3u, sim::RngMode::Original};
    party::Inventory inventory{};
    inventory.currency = extras::VanillaCaps::kMaxZenny;
    const auto rewards = CombatResolver{}.AwardVictory(roster, std::array{enemy, enemy}, std::array{ally},
                                                       {.vanilla_caps = false}, rng, &inventory);
    CHECK(rewards.total_xp == 7);
    CHECK(inventory.currency == extras::VanillaCaps::kMaxZenny + 2);
    REQUIRE(rewards.drops.size() == 1u);
    CHECK(rewards.drops.front().first == 4u);
}

TEST_CASE("Imported battle availability flags do not turn an offensive spell into a revival") {
    using namespace bof3::battle;
    GameContent content{};
    constexpr u32 kFireSpell = 91u;
    constexpr u32 kBattleAllOpponents = (1u << 1) | (1u << 4) | (1u << 5);
    content.abilities.push_back(Ability{.name = "Spark",
                                        .id = kFireSpell,
                                        .cost = 2u,
                                        .power = 40u,
                                        .elements = kElementFire,
                                        .type = 2u,
                                        .flags = kBattleAllOpponents,
                                        .ability_flags = 0u});
    BattleRoster roster{};
    const auto caster = roster.CreateActor();
    const auto living = roster.CreateActor();
    const auto fallen = roster.CreateActor();
    roster.Find(living)->combatant.is_ally = false;
    roster.Find(fallen)->combatant.is_ally = false;
    roster.Find(fallen)->vitals.hp = 0;
    const auto hp = roster.Find(living)->vitals.hp;
    const auto ap = roster.Find(caster)->vitals.ap;
    sim::DeterministicRng rng{8u, sim::RngMode::Original};
    const auto result =
        CombatResolver::ResolveMagic(roster, &content, caster, {.kind = ActionKind::Ability, .action_id = kFireSpell},
                                     std::array{caster}, std::array{living, fallen}, FormationId::Normal, {}, rng);
    CHECK(result.hits_landed == 1u);
    CHECK(roster.Find(living)->vitals.hp < hp);
    CHECK(roster.Find(fallen)->vitals.hp == 0);
    CHECK(roster.Find(caster)->vitals.ap == ap - 2);
}

TEST_CASE("Battle command selection keeps the chosen skill and addresses expanded parties") {
    using namespace bof3::battle;
    BattleRoster roster{};
    const auto target = roster.CreateActor();
    const std::array pool{target};
    CommandRing ring{};
    ring.SetTargetPool(pool);
    REQUIRE(ring.HandleInput({.right = true, .confirm = true}).open_ability_menu);
    ring.SetSelectedAbility(kAbilityLastResort);
    CHECK(ring.HandleInput({.confirm = true}).choice.action_id == kAbilityLastResort);
    REQUIRE(ring.HandleInput({.down = true, .confirm = true}).open_item_menu);
    ring.SetSelectedItem(42u);
    CHECK(ring.HandleInput({.confirm = true}).choice.action_id == 42u);

    std::array<BattleSelection::Combatant, 6> members{};
    members.back().present = true;
    std::array<u8, 6> order{};
    const BattleSelection::State state{.party = members};
    BattleSelection selection{};
    REQUIRE(selection.build_command_order(state, order, selection) == 1u);
    CHECK(order.front() == 5u);
    CHECK(selection.target_next(state, 0u, selection) == 5u);
    party::PartyRoster party{};
    Item item{};
    item.id = 9u;
    item.eligible = 1u;
    CHECK_FALSE(party.CanEquip(item, 65u));
    auto& permitted = party.equipment_eligibility[item.id];
    permitted.resize(66u);
    permitted.Set(65u);
    CHECK(party.CanEquip(item, 65u));
    CHECK_FALSE(party.CanEquip(item, 1u));
}

TEST_CASE("Physical skills, breaths and support effects use distinct retail rules") {
    using namespace bof3::battle;
    CHECK(AbilityActionFor(91u).bmagic_id == 91u);
    CHECK(AbilityActionFor(193u).bmagic_id == 91u);
    CHECK(AbilityActionFor(120u).bmagic_id == 120u);
    CHECK(AbilityActionFor(5u).effect == AbilityEffectKind::Strike);
    CHECK(AbilityActionFor(227u).effect == AbilityEffectKind::Dragon);
    CHECK(AbilityActionFor(300u).bmagic_id == 300u);
    BattleRoster roster{};
    const auto caster = roster.CreateActor();
    const auto target = roster.CreateActor();
    auto& user = *roster.Find(caster);
    auto& foe = *roster.Find(target);
    user.base = {.max_hp = 300, .max_ap = 50, .power = 60, .defense = 20};
    user.vitals = {.hp = 300, .ap = 25};
    user.flags.always_hits = true;
    foe.base = {.max_hp = 500, .max_ap = 100, .defense = 10};
    foe.vitals = {.hp = 500, .ap = 100};
    foe.combatant.is_ally = false;
    (void)roster.ResolveAllDirtyStats();
    sim::DeterministicRng rng{8u, sim::RngMode::Original};
    const auto cast = [&](u32 id) {
        return CombatResolver::ResolveMagic(roster, nullptr, caster,
                                            {.kind = ActionKind::Ability, .action_id = id, .target = target},
                                            std::array{caster}, std::array{target}, FormationId::Normal, {}, rng);
    };
    CHECK(cast(kAbilityLastResort).buff_applied);
    CHECK(user.stats.power == 80);
    CHECK(user.stats.defense == 0);
    CHECK(foe.vitals.hp == 500);
    (void)roster.RecomputeStats(caster);
    CHECK(user.stats.power == 80);
    CHECK(cast(119u).hits_landed == 2u);
    foe.vitals.hp = 500;
    const auto breath = cast(120u);
    CHECK(breath.total_amount >= 75);
    CHECK(breath.total_amount <= 110);
    CHECK(cast(78u).hit);
    CHECK(foe.vitals.ap == 80);
    CHECK(user.vitals.ap == 45);
    foe.vitals.hp = 1;
    CHECK(cast(165u).hit);
    CHECK(foe.vitals.hp == 1);
    Ability buff{};
    buff.id = kAbilityMight;
    CHECK(CombatResolver::TargetsOwnSide(buff));
    buff.id = kAbilityBlunt;
    CHECK_FALSE(CombatResolver::TargetsOwnSide(buff));
    buff.id = kAbilityRaiseDead;
    CHECK(CombatResolver::Revives(buff));
}

TEST_CASE("Enemy tickets fall back to a legal action against the last standing ally") {
    using namespace bof3::battle;
    EnemyTicketState state{};
    const std::array candidates{EnemyTicketCandidate{.preferred_role = EnemyActionRole::Aoe, .preferred_target = 1u}};
    std::array<EnemyTicketDecision, 1> decisions{};
    REQUIRE(DecideEnemyRoundTickets(ResolveTicketPresetConfig(EnemyTicketPreset::Auto), state, candidates,
                                    std::array{2u}, decisions) == 1u);
    CHECK(decisions.front().assigned_role == EnemyActionRole::Attack);
    CHECK(decisions.front().assigned_target == 2u);
}

TEST_CASE("Examine learning, Dragon upkeep/rewind, StatusFade RNG parity, combat effects, and DevRoom fallback") {
    using namespace bof3::battle;
    using namespace bof3::extras;

    BattleRoster roster{};
    auto add_actor = [&](bool ally, u8 slot, u32 cid, u32 eid, i64 hp, i64 ap, i64 pwr, i64 def, i64 agi, i64 intel) {
        BattleActor act{};
        act.combatant = {.slot = slot, .enemy_id = eid, .is_ally = ally};
        act.identity.character_id = cid;
        act.base = {.level = 20,
                    .max_hp = hp,
                    .max_ap = ap,
                    .power = pwr,
                    .defense = def,
                    .agility = agi,
                    .intelligence = intel};
        act.vitals = {.hp = hp, .ap = ap};
        return roster.CreateActor(std::move(act));
    };
    const BattlerId ryu = add_actor(true, 0u, 0u, 0u, 200, 60, 40, 25, 35, 30);
    const BattlerId peco = add_actor(true, 1u, kCharacterIdPeco, 0u, 220, 40, 30, 35, 15, 15);
    const BattlerId foe = add_actor(false, 0u, 0u, 5u, 300, 50, 35, 20, 10, 10);
    (void)roster.ResolveAllDirtyStats();
    const std::array<BattlerId, 2> allies{ryu, peco};
    const std::array<BattlerId, 1> enemies{foe};
    CombatResolver resolver{};
    sim::DeterministicRng rng{0xBEEFu, sim::RngMode::Original};

    // Examine + skill learning.
    CHECK((kBattleLearnOdds[2] == 4u && kBattleLearnOddsPeco[2] == 3u));
    CHECK(resolver
              .ResolveAction(roster, nullptr, peco, {.kind = ActionKind::Examine, .target = foe}, allies, enemies,
                             FormationId::Normal, 0u, false, {}, rng)
              .executed);
    CHECK((roster.Find(peco)->flags.examining && roster.Find(peco)->flags.examine_target == foe));
    std::vector<u32> learned{};
    CHECK(CombatResolver::PickSkillLearner(roster, foe, 46u, 0u, true, peco, false, allies, learned, rng).learner ==
          peco);
    CHECK((CombatResolver::LearnPendingSkills(roster, allies, 46u, true, nullptr, &learned).learned &&
           learned == std::vector<u32>{46u}));

    CHECK_FALSE(CombatResolver::PickSkillLearner(roster, foe, 46u, 0u, true, peco, false, allies, learned, rng).picked);
    roster.Find(peco)->flags.can_counter = true;
    roster.Find(peco)->flags.reprisal_pct = 100u;
    roster.Find(peco)->stats.evasion = 0.0;
    CHECK_FALSE(resolver.ResolveAttack(roster, foe, peco, allies, FormationId::Normal, {}, rng).countered);

    // Dragon transform + upkeep revert.
    party::DragonCatalog dragons{};
    const GameplayFixes all_fixes = GameplayFixes::AllEnabled();
    CombatOptions dopts{.fixes = &all_fixes,
                        .dragon_catalog = &dragons,
                        .dragon_genes = {party::GeneId::Infinity, party::GeneId::Empty, party::GeneId::Empty}};
    roster.Find(ryu)->affinity.resistance[0] = 6u;
    const auto initial_resistance = roster.Find(ryu)->affinity.resistance;
    roster.Find(ryu)->vitals.hp = 87;
    const i64 pwr0 = roster.Find(ryu)->stats.power;
    roster.Find(ryu)->queued_genes = dopts.dragon_genes;
    dopts.dragon_genes.fill(party::GeneId::Empty);
    CHECK(resolver
              .ResolveAction(roster, nullptr, ryu,
                             {.kind = ActionKind::Dragon, .action_id = kAbilityAccession, .target = ryu}, allies,
                             enemies, FormationId::Normal, 0u, false, dopts, rng)
              .dragon_transformed);
    CHECK((roster.Find(ryu)->active_dragon.active && roster.Find(ryu)->active_dragon.berserk &&
           roster.Find(ryu)->stats.power > pwr0));
    CHECK(roster.Find(ryu)->vitals.hp == roster.Find(ryu)->stats.max_hp);
    roster.Find(ryu)->vitals.ap = 1;
    CHECK((CombatResolver::StepDragonUpkeep(roster, ryu, 20, dopts).dragon_reverted &&
           !roster.Find(ryu)->active_dragon.active));

    CHECK(roster.Find(ryu)->vitals.hp == 87);
    CHECK(roster.Find(ryu)->affinity.resistance == initial_resistance);
    CHECK(roster.Find(ryu)->dragon_form.genes.empty());

    // StatusFade || logic + exact RNG draw parity across Sleep, Blind/Paralyze, Sleep+Confuse, counter==0.
    constexpr StatusFade kFade{};
    CHECK((StatusFade::IsAutoRecoverableStatus(kBattleStatusSleeping) &&
           StatusFade::IsAutoRecoverableStatus(kBattleStatusConfused) &&
           !StatusFade::IsAutoRecoverableStatus(kBattleStatusBlind) &&
           !StatusFade::IsAutoRecoverableStatus(kBattleStatusParalyzed) && !kFade.RollRecovery(0u, 7u, 0, 0) &&
           kFade.RollRecovery(1u, 0u, 10, 9999) && kFade.RollRecovery(1u, 6u, 99, 100) &&
           !kFade.RollRecovery(1u, 0u, 99, 9999)));

    constexpr u64 kSeed = 0x13579BDFULL;
    auto check_recovery_rng = [&](u32 mask, u8 turns, u8 resist, u32 expected_draws, u32 expected_rec,
                                  u32 expected_rem) {
        auto* p = roster.Find(peco);
        p->ailments.mask = mask;
        p->ailments.turns.fill(turns);
        p->affinity.resistance.fill(resist);
        sim::DeterministicRng r_act{kSeed, sim::RngMode::Original};
        sim::DeterministicRng r_ora{kSeed, sim::RngMode::Original};
        for (u32 i = 0; i < expected_draws; ++i) (void)r_ora.Range(0u, (i % 2u == 0u) ? 99u : 9999u);
        const u32 rec = CombatResolver::TickRoundEndStatusRecovery(roster, peco, r_act);
        CHECK((rec == expected_rec && p->ailments.mask == expected_rem &&
               r_act.Range(0u, 9999u) == r_ora.Range(0u, 9999u)));
    };
    check_recovery_rng(kBattleStatusBlind | kBattleStatusParalyzed, 3u, 6u, 0u, 0u,
                       kBattleStatusBlind | kBattleStatusParalyzed);
    check_recovery_rng(kBattleStatusSleeping | kBattleStatusConfused, 2u, 6u, 4u,
                       kBattleStatusSleeping | kBattleStatusConfused, 0u);
    check_recovery_rng(kBattleStatusSleeping, 0u, 6u, 2u, 0u, kBattleStatusSleeping);

    // Multipliers, Pilfer, Silence, Egg hatch, Berserk KO, Influence, AlwaysHits + wake.
    AddStatMultiplierClamped(roster, ryu, BattleStatIndex::Power, 80);
    CHECK(roster.Find(ryu)->flags.stat_multipliers[0] == 50);
    AddStatMultiplierClamped(roster, ryu, BattleStatIndex::Power, -100);
    CHECK(roster.Find(ryu)->flags.stat_multipliers[0] == -25);
    CHECK((CombatResolver::PilferAgiScale(55) == 12 && CombatResolver::PilferAgiScale(0) == 8 &&
           CombatResolver::PilferAgiScale(-60) == 4));
    CHECK(CombatResolver::ApplyStatusWithExclusion(roster, ryu, kBattleStatusSilenced));
    CHECK(CombatResolver::ResolveMagic(roster, nullptr, ryu,
                                       {.kind = ActionKind::Ability, .action_id = 91u, .target = foe}, allies, enemies,
                                       FormationId::Normal, {}, rng)
              .silenced_blocked);
    CHECK(CombatResolver::ApplyStatusWithExclusion(roster, ryu, kBattleStatusEgg));
    CHECK((roster.Find(ryu)->ailments.mask & kBattleStatusSilenced) == 0u);
    roster.Find(ryu)->vitals.hp = 10;
    for (u8 t = 0; t < 4; ++t) CHECK_FALSE(CombatResolver::StepRoundEndEggHatch(roster, ryu));
    CHECK((CombatResolver::StepRoundEndEggHatch(roster, ryu) &&
           roster.Find(ryu)->vitals.hp == roster.Find(ryu)->stats.max_hp));

    auto* ryu_actor = roster.Find(ryu);
    REQUIRE(ryu_actor != nullptr);
    ryu_actor->flags.stat_multipliers.fill(0);
    ryu_actor->dirty_stats = true;
    (void)roster.RecomputeStats(ryu);
    const i64 bpwr = roster.Find(ryu)->stats.power;
    (void)CombatResolver::ResolveMagic(roster, nullptr, ryu,
                                       {.kind = ActionKind::Ability, .action_id = kAbilityBerserk, .target = ryu},
                                       allies, enemies, FormationId::Normal, {}, rng);
    CHECK(roster.Find(ryu)->stats.power == bpwr * 3);
    CHECK((!CombatResolver::StepRoundEndBerserkCharge(roster, ryu) &&
           !CombatResolver::StepRoundEndBerserkCharge(roster, ryu) &&
           CombatResolver::StepRoundEndBerserkCharge(roster, ryu) && !roster.Find(ryu)->vitals.Alive()));

    roster.Find(ryu)->vitals.hp = 100;
    const InfluenceState inf{.active = true, .caster = ryu, .target = peco};
    roster.Find(foe)->stats.intelligence = 1;
    CHECK((CombatResolver::ResolveInfluenceTarget(roster, inf, ryu, foe, false, false) == peco &&
           CombatResolver::ResolveInfluenceTarget(roster, inf, foe, ryu, false, false) == peco));
    roster.Find(ryu)->flags.always_hits = true;
    roster.Find(foe)->flags.enemy_event_evade = true;
    roster.Find(foe)->ailments.mask = kBattleStatusConfused;
    CHECK((resolver.ResolveAttack(roster, ryu, foe, allies, FormationId::Normal, {}, rng).hit &&
           (roster.Find(foe)->ailments.mask & kBattleStatusConfused) == 0u));

    // Single-owner Dragon AP upkeep guard + rewind.
    using namespace sim::scaling;
    i64 ap = 14;
    bool active = true;
    DragonApTurnState dts{};
    auto step_upkeep = [&](i32 round) {
        if (!active || dts.HasResolvedRound(round) || IsDragonFormRevertedThisRound(dts, round)) return;
        const auto res = ResolveDragonApUpkeep(dts, round, ap, 10, 0);
        if (dts.phase == DragonApTurnPhase::Reverted) {
            active = false;
            NotifyDragonFormReverted(dts, round);
            return;
        }
        ap = std::max<i64>(0, ap - res.upkeep_cost);
    };
    step_upkeep(1);
    step_upkeep(1);
    CHECK((ap == 4 && active && dts.HasResolvedRound(1)));
    const auto snap_ap = ap;
    const auto snap_act = active;
    const auto snap_dts = dts;
    step_upkeep(2);
    CHECK((!active && ap == 4 && IsDragonFormRevertedThisRound(dts, 2) &&
           ConsumeDragonApRegenHook(dts, 2, false, 8).clear_regen_acc));
    ap = snap_ap;
    active = snap_act;
    dts = snap_dts;
    step_upkeep(1);
    CHECK((ap == 4 && active));
    step_upkeep(2);
    CHECK((!active && IsDragonFormRevertedThisRound(dts, 2)));

    // DevRoom procedural vs disc-backed fallback.
    FieldMap proc{};
    FieldMap backed{};
    BuildDevRoomFieldMap(proc, nullptr);
    CHECK((proc.width == kDevRoomMapWidth && proc.placements[0].image.width == 16u &&
           proc.placements[0].image.height == 24u));
    GameContent disc{};
    FieldMap ds{};
    ds.area_id = "area018";
    ds.width = 32u;
    ds.height = 28u;
    ds.tiles.assign(32u * 28u, 1u);
    ds.cell_flags.assign(32u * 28u, CellFlags::None);
    ds.atlas.assign(64u, ::core::byte{0x77});
    ds.atlas_width = 4u;
    ds.atlas_height = 4u;
    disc.areas.push_back(std::move(ds));
    disc.area_manifest.push_back(AreaEntry{"area018", "emi/area/area018", 0u});
    sim::RenderImage dnpc{};
    dnpc.width = 24u;
    dnpc.height = 32u;
    dnpc.rgba.assign(24u * 32u * 4u, ::core::byte{0xAA});
    disc.sprites.push_back(std::move(dnpc));
    BuildDevRoomFieldMap(backed, &disc);
    CHECK((backed.width == 32u && backed.height == 28u && backed.atlas_width == 4u && backed.units.empty() &&
           backed.placements[0].image.width == 24u && backed.placements[0].image.height == 32u));
}

} // namespace
