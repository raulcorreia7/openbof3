#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/bmagic_rules.hpp>
#include <bof3/systems/battle/boss_rules.hpp>
#include <bof3/systems/battle/combat_formulas.hpp>
#include <bof3/systems/battle/damage.hpp>
#include <bof3/systems/battle/damage_numbers_policy.hpp>
#include <bof3/systems/battle/encounter_pacing.hpp>
#include <bof3/systems/battle/flow.hpp>
#include <bof3/systems/battle/party.hpp>
#include <bof3/systems/battle/rewards.hpp>
#include <bof3/systems/battle/round_end.hpp>
#include <bof3/systems/battle/selection.hpp>
#include <bof3/systems/battle/status_fade.hpp>
#include <bof3/systems/battle/turn_order.hpp>
#include <bof3/systems/battle/turn_queue.hpp>
#include <bof3/systems/battle/turn_vitals.hpp>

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

TEST_CASE("BattleDamage, modifiers, EncounterPacing, and BattleFlow") {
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

} // namespace
