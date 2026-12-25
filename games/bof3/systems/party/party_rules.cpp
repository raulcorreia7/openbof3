#include <bof3/systems/party/field_modes.hpp>
#include <bof3/systems/party/ladder_climb.hpp>
#include <bof3/systems/party/ladder_policy.hpp>
#include <bof3/systems/party/ladder_transit.hpp>
#include <bof3/systems/party/leader_switch.hpp>
#include <bof3/systems/party/party_modes_policy.hpp>
#include <bof3/systems/party/party_state.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace bof3 {

namespace internal {

bool UniqueIds(std::span<const StableID> ids) noexcept {
    if (ids.size() < 2) return true;
    for (usize i = 0; i < ids.size(); ++i) {
        for (usize j = i + 1; j < ids.size(); ++j) {
            if (ids[i] == ids[j]) return false;
        }
    }
    return true;
}

bool HasId(std::span<const StableID> ids, StableID id) noexcept {
    return std::ranges::find(ids, id) != ids.end();
}

bool SameIds(std::span<const StableID> lhs, std::span<const StableID> rhs) noexcept {
    if (lhs.size() != rhs.size()) return false;
    return std::ranges::all_of(lhs, [rhs](StableID id) { return HasId(rhs, id); });
}

StableID VacantId(std::span<const StableID> first, std::span<const StableID> second) noexcept {
    auto id = std::numeric_limits<StableID>::max();
    while (HasId(first, id) || HasId(second, id)) --id;
    return id;
}

bool SameStats(const CharacterStats& lhs, const CharacterStats& rhs) noexcept {
    return lhs.hp == rhs.hp && lhs.ap == rhs.ap && lhs.strength == rhs.strength && lhs.defense == rhs.defense &&
           lhs.agility == rhs.agility && lhs.intelligence == rhs.intelligence && lhs.level == rhs.level &&
           lhs.experience == rhs.experience;
}

} // namespace internal

bool PartyInventory::Valid() const {
    if (ids.size() != quantities.size()) return false;
    for (usize i = 0; i < ids.size(); ++i) {
        if (!ids[i] || !quantities[i]) return false;
    }
    return internal::UniqueIds(ids);
}

InventoryRules::Result PartyInventory::Add(const InventoryRules& rules, StableID item, Quantity amount,
                                           Quantity limit) {
    if (!item || !amount) return InventoryRules::Result::Rejected;
    const auto match = std::ranges::find(ids, item);
    if (match == ids.end()) return AddNew(rules, item, amount, limit);
    const auto index = static_cast<usize>(match - ids.begin());
    const auto result = rules.Add(Row(), item, amount, limit);
    if (index < quantities.size() && !quantities[index]) Compact();
    return result;
}

bool PartyInventory::Remove(const InventoryRules& rules, StableID item, Quantity amount) {
    if (!rules.Remove(Row(), item, amount)) return false;
    Compact();
    return true;
}

PartyInventory::Quantity PartyInventory::Count(StableID item) const noexcept {
    if (!item) return 0;
    const auto match = std::ranges::find(ids, item);
    if (match == ids.end()) return 0;
    const auto index = static_cast<usize>(match - ids.begin());
    return index < quantities.size() ? quantities[index] : 0;
}

InventoryRules::Result PartyInventory::AddNew(const InventoryRules& rules, StableID item, Quantity amount,
                                              Quantity limit) {
    ids.push_back(0);
    quantities.push_back(0);
    const auto result = rules.Add(Row(), item, amount, limit);
    if (result != InventoryRules::Result::Inserted) {
        ids.pop_back();
        quantities.pop_back();
    }
    return result;
}

void PartyInventory::Compact() noexcept {
    if (ids.size() != quantities.size()) return;
    usize write = 0;
    for (usize read = 0; read < ids.size(); ++read) {
        if (!ids[read] || !quantities[read]) continue;
        if (write != read) {
            ids[write] = ids[read];
            quantities[write] = quantities[read];
        }
        ++write;
    }
    ids.resize(write);
    quantities.resize(write);
}

Vitals::Result PartyMember::AdjustVitals(Vitals::Gauge gauge, Vitals::Action action, i64 amount,
                                         const Vitals& rules) noexcept {
    if (gauge == Vitals::Gauge::Willpower) return {0, false};
    const bool health = gauge == Vitals::Gauge::Health;
    auto& current = health ? vitals.health : vitals.ability;
    const auto maximum = health ? stats.hp : stats.ap;
    const auto result = rules.update(Vitals::Change{gauge, action, current, maximum, amount});
    if (result.applied) current = result.value;
    return result;
}

bool PartyMember::operator==(const PartyMember& other) const {
    return id == other.id && equipment == other.equipment && internal::SameStats(stats, other.stats) &&
           vitals == other.vitals;
}

PartyMember* PartyState::find(StableID id) noexcept {
    const auto match = std::ranges::find(members, id, &PartyMember::id);
    return match == members.end() ? nullptr : &*match;
}

const PartyMember* PartyState::find(StableID id) const noexcept {
    const auto match = std::ranges::find(members, id, &PartyMember::id);
    return match == members.end() ? nullptr : &*match;
}

bool PartyState::Valid() const {
    if (!inventory.Valid()) return false;
    return MembersValid() && OrdersValid();
}

bool PartyState::SpendZenny(Quantity amount, const InventoryRules& rules) noexcept {
    const auto change = rules.spend_zenny(wallet.held, amount);
    if (!change.accepted) return false;
    wallet.held = change.quantity;
    return true;
}

bool PartyState::operator==(const PartyState& other) const {
    return members == other.members && field_order == other.field_order && battle_order == other.battle_order &&
           inventory == other.inventory && wallet.held == other.wallet.held && wallet.earned == other.wallet.earned;
}

bool PartyState::MembersValid() const {
    std::vector<StableID> ids;
    ids.reserve(members.size());
    for (const auto& member : members) {
        if (!member.Valid()) return false;
        ids.push_back(member.id);
    }
    return internal::UniqueIds(ids);
}

bool PartyState::OrdersValid() const {
    if (field_order.size() != battle_order.size()) return false;
    if (!internal::UniqueIds(field_order) || !internal::UniqueIds(battle_order)) return false;
    if (!internal::SameIds(field_order, battle_order)) return false;
    return AllOwned(field_order) && AllOwned(battle_order);
}

bool PartyState::AllOwned(std::span<const StableID> order) const noexcept {
    return std::ranges::all_of(order, [this](StableID id) { return find(id) != nullptr; });
}

void PartyLadder::DefaultMount(const PartyLadder& self, MountPhase phase, const ClimbEffects& fx) {
    switch (phase) {
    case MountPhase::ApproachBegin:
        self.mount_approach_begin(self.rules, fx);
        if (fx.leader() && fx.can_scroll()) fx.scroll_walk();
        fx.set_phase(static_cast<u32>(MountPhase::Approach));
        break;
    case MountPhase::Approach:
        if (self.mount_approach(self.rules, fx)) fx.set_phase(static_cast<u32>(MountPhase::Turn));
        break;
    case MountPhase::Turn:
        if (self.mount_turn(self.rules, fx)) fx.set_phase(static_cast<u32>(MountPhase::TurnWait));
        break;
    case MountPhase::TurnWait:
        if (self.mount_turn_wait(self.rules, fx)) fx.set_phase(static_cast<u32>(MountPhase::Lower));
        break;
    case MountPhase::Lower:
        if (self.mount_lower(self.rules, fx)) {
            fx.set_step(ClimbStep::Ladder);
            fx.set_phase(static_cast<u32>(MountPhase::ApproachBegin));
        }
        break;
    }
}

void PartyLadder::DefaultDismount(const PartyLadder& self, DismountPhase phase, const ClimbEffects& fx) {
    switch (phase) {
    case DismountPhase::Begin:
        self.dismount_begin(self.rules, fx);
        fx.set_phase(static_cast<u32>(DismountPhase::Rise));
        break;
    case DismountPhase::Rise:
        if (self.dismount_rise(self.rules, fx)) fx.set_phase(static_cast<u32>(DismountPhase::ExitBegin));
        break;
    case DismountPhase::ExitBegin:
        if (self.dismount_exit_begin(self.rules, fx)) {
            if (fx.leader() && fx.can_scroll()) fx.scroll_walk();
            fx.set_phase(static_cast<u32>(DismountPhase::Exit));
        }
        break;
    case DismountPhase::Exit:
        (void)self.dismount_exit(self.rules, fx);
        break;
    }
}

void PartyLadder::DefaultClimbLadder(const PartyLadder& self, ClimbMode mode, const ClimbEffects& fx) {
    const ClimbInput input =
        mode == ClimbMode::Leader ? fx.leader_input() : self.follower_action(self.rules, fx.follower_guide());
    switch (input) {
    case ClimbInput::Up:
        self.climb_up(self.rules, fx);
        break;
    case ClimbInput::Down:
        self.climb_down(self.rules, fx);
        break;
    case ClimbInput::JumpOff:
        self.jump_off(self.rules, fx);
        break;
    case ClimbInput::None:
        break;
    }
    if (mode == ClimbMode::Leader && fx.can_scroll()) {
        fx.scroll_advance(fx.height());
        fx.scroll_walk();
    }
}

void PartyLadder::DefaultClimb(const PartyLadder& self, ClimbMode mode, ClimbStep step, u32 phase,
                               const ClimbEffects& fx) {
    switch (step) {
    case ClimbStep::Grab:
        self.grab(self.rules, fx);
        fx.set_step(ClimbStep::Ladder);
        break;
    case ClimbStep::Mount:
        if (phase <= static_cast<u32>(MountPhase::Lower)) self.mount(self, static_cast<MountPhase>(phase), fx);
        break;
    case ClimbStep::Ladder:
        self.climb_ladder(self, mode, fx);
        break;
    case ClimbStep::Dismount:
        if (phase <= static_cast<u32>(DismountPhase::Exit)) self.dismount(self, static_cast<DismountPhase>(phase), fx);
        break;
    }
}

void PartyModes::DefaultLeaderSwitch(const PartyModes& rules, SwitchStep step, const SwitchEffects& fx) {
    switch (step) {
    case SwitchStep::Gather:
        party_modes::GatherSwitchMembers(rules.switch_offsets, rules.max_step_height, fx);
        return;
    case SwitchStep::SpinDarken:
        party_modes::SpinDarkenMembers(rules.spin_frames, fx);
        return;
    case SwitchStep::PlaceMembers:
        party_modes::PlaceSwitchMembers(rules.switch_offsets, rules.max_step_height, rules.spin_frames,
                                        rules.switch_camera_speed, rules.camera_steps, fx);
        return;
    case SwitchStep::SpinRestore:
        party_modes::SpinRestoreMembers(fx);
        return;
    case SwitchStep::End:
        if (!fx.camera_moving()) fx.finish_switch();
        return;
    }
}

void PartyModes::DefaultPersonalAction(const PartyModes& rules, const PersonalState& state, const PersonalEffects& fx) {
    party_modes::RunPersonalAction(rules.personal_range, rules.wide_personal_range, state, fx);
}

namespace party_modes {

void RunFrame(const FrameEffects& fx) {
    fx.gather();
    if (!fx.locked(0)) fx.update_leader();
    for (u32 slot = 1; slot < fx.party_size(); ++slot) {
        if (!fx.locked(slot)) fx.update_follower(slot);
    }
}

void RunMenu(u32 step, const MenuEffects& fx) {
    if (step == 0)
        fx.request_menu();
    else if (step == 1 && !fx.menu_open())
        fx.close_menu();
}

void RunBattleGather(u32 step, const BattleGatherEffects& fx) {
    if (step == 0) {
        if (fx.is_random()) {
            fx.roll_preemptive();
        } else {
            const u32 count = fx.party_size(false);
            for (u32 i = 1; i < count; ++i) fx.prepare_follower(i);
            fx.clear_indicator();
        }
        fx.set_wait_step();
        return;
    }
    if (step != 1) return;
    if (fx.indicator_pending()) {
        if (fx.indicator_done()) fx.clear_indicator();
        return;
    }
    const u32 count = fx.party_size(true);
    for (u32 i = 1; i < count; ++i) {
        if (!fx.follower_ready(i)) return;
    }
    fx.start_battle();
}

void RunPersonalAction(f64 personal_range, f64 wide_personal_range, const PersonalState& state,
                       const PersonalEffects& fx) {
    bool cancel = state.cancel_input;
    if (state.follower) {
        const f64 range = state.target_wide ? wide_personal_range : personal_range;
        const bool far = std::fabs(state.x - state.target_x) > range || std::fabs(state.y - state.target_y) > range;
        cancel = state.walk_locked || state.leader_busy || state.request_active || far;
    }
    if (cancel)
        fx.clear_mode();
    else
        fx.run_handler();
    if (fx.mode_cleared()) fx.finish();
}

bool CanFollowerResume(bool active) noexcept {
    return !active;
}

u32 CameraStepsDefault(f64 dx, f64 dy) noexcept {
    const f64 span = std::max(std::fabs(dx), std::fabs(dy));
    return static_cast<u32>(std::floor(span * kCameraStepsPerCell));
}

i32 CameraHeightDeltaDefault(i32 rise, u32 steps) noexcept {
    return steps ? rise / static_cast<i32>(steps) : 0;
}

bool TestSpot(const SwitchEffects& fx, f64 x, f64 y, u32 width, i32 max_step) {
    const i32 value = fx.read_height(x, y);
    const u32 saved = fx.save_and_clear_timer();
    if (fx.probe_spot(x, y, width, value)) return false;
    if (std::abs(fx.leader_height() - value) <= max_step) {
        fx.stage_xy(x, y);
        fx.stage_height(fx.read_height(x, y));
        fx.restore_timer(saved);
        return true;
    }
    return false;
}

bool TestPath(const SwitchEffects& fx, f64 x, f64 y, u32 width, i32 max_step) {
    const f64 lx = fx.leader_x();
    const f64 ly = fx.leader_y();
    const i32 span_x = static_cast<i32>(std::floor(std::fabs(x - lx) * 2.0));
    const i32 span_y = static_cast<i32>(std::floor(std::fabs(y - ly) * 2.0));
    const i32 dir_x = (std::floor(x) > std::floor(lx)) - (std::floor(x) < std::floor(lx));
    const i32 dir_y = (std::floor(y) > std::floor(ly)) - (std::floor(y) < std::floor(ly));
    for (i32 i = 0; i <= span_x; ++i) {
        const f64 px = fx.leader_x() + dir_x * (i * 0.5);
        const i32 value = fx.read_height(px, y);
        if (std::abs(fx.leader_height() - value) > max_step) return false;
        if (fx.probe_spot(px, y, width, value)) return false;
    }
    for (i32 i = 0; i <= span_y; ++i) {
        const f64 py = fx.leader_y() + dir_y * (i * 0.5);
        const i32 value = fx.read_height(x, py);
        if (std::abs(fx.leader_height() - value) > max_step) return false;
        if (fx.probe_spot(x, py, width, value)) return false;
    }
    return true;
}

bool PlaceMember(const std::array<Offset, kSwitchOffsetCount>& offsets, i32 max_step_height, const SwitchEffects& fx,
                 u32 member, u32 slot, u32 facing) {
    if (!fx.leader_on_map() && slot != 0) {
        const auto off = offsets[(facing & kFacingMask) * 2u + ((slot - 1u) & 1u)];
        if (TestSpot(fx, fx.leader_x() + off.x * 0.5, fx.leader_y() + off.y * 0.5, fx.member_width(member),
                     max_step_height) &&
            TestPath(fx, fx.staged_x(), fx.staged_y(), fx.member_width(member), max_step_height))
            return true;
    }
    return TestSpot(fx, fx.leader_x(), fx.leader_y(), fx.member_width(member), max_step_height);
}

void GatherSwitchMembers(const std::array<Offset, kSwitchOffsetCount>& offsets, i32 max_step_height,
                         const SwitchEffects& fx) {
    u32 count = fx.party_size();
    const u32 facing = fx.leader_facing();
    for (u32 i = 0; i < count; ++i) {
        fx.select_member(i);
        const u32 slot = i == 0 ? count - 1 : i - 1;
        if (PlaceMember(offsets, max_step_height, fx, i, slot, facing) && i != 0) fx.mark_switching(i);
        count = fx.party_size();
    }
    fx.select_leader(false);
    for (u32 i = 1; i < fx.party_size(); ++i) {
        if (fx.member_mode(i) == kSwitchMemberMode) {
            fx.advance_step();
            return;
        }
    }
    fx.set_step(static_cast<u32>(SwitchStep::End));
}

void SpinDarkenMembers(u32 spin_frames, const SwitchEffects& fx) {
    const u32 frames = fx.spin_leader(1);
    const i32 limit = -static_cast<i32>(frames << kTintFrameShift);
    for (u32 i = 1; i < fx.party_size(); ++i) {
        fx.select_member(i);
        if (fx.member_mode(i) == kSwitchMemberMode && limit < fx.member_tint(i)) fx.set_member_tint(i, limit);
    }
    fx.select_leader(false);
    if (fx.leader_timer() == spin_frames) fx.advance_step();
}

void PlaceSwitchMembers(const std::array<Offset, kSwitchOffsetCount>& offsets, i32 max_step_height, u32 spin_frames,
                        u32 camera_speed, u32 (*steps_fn)(f64, f64) noexcept, const SwitchEffects& fx) {
    const u32 saved = fx.saved_flags();
    u32 prev = 0;
    for (u32 i = 1; i < fx.party_size(); ++i) {
        if (fx.member_mode(i) == kSwitchMemberMode) {
            fx.swap_members(prev, i);
            prev = i;
        }
    }
    for (u32 i = 0; i < fx.party_size(); ++i) {
        if (fx.member_mode(i) != kSwitchMemberMode) continue;
        fx.load_member(i, saved);
        if (i != 0) fx.set_follower_facing(i, fx.leader_facing() ^ kOppositeFacingXor);
        (void)PlaceMember(offsets, max_step_height, fx, i, i, fx.member_facing(i));
        const f64 px = fx.staged_x();
        const f64 py = fx.staged_y();
        fx.set_member_xy(i, px, py);
        fx.set_member_height(i, fx.read_height(px, py));
        fx.select_script(fx.member_facing(i));
    }
    fx.select_leader(true);
    const auto cam = fx.camera();
    const f64 lx = fx.leader_x();
    const f64 ly = fx.leader_y();
    fx.apply_camera(camera_speed, lx, ly, fx.leader_height() - cam.height, steps_fn(cam.x - lx, cam.y - ly));
    fx.set_leader_timer(spin_frames);
    fx.advance_step();
}

void SpinRestoreMembers(const SwitchEffects& fx) {
    const u32 level = fx.spin_leader(-1);
    const i32 tint = -static_cast<i32>(level << kTintFrameShift);
    for (u32 i = 1; i < fx.party_size(); ++i) {
        fx.select_member(i);
        if (fx.member_mode(i) == kSwitchMemberMode) fx.set_member_tint(i, tint);
    }
    fx.select_leader(true);
    if (fx.leader_timer() == 0) {
        for (u32 i = 1; i < fx.party_size(); ++i) {
            fx.select_member(i);
            if (fx.member_mode(i) == kSwitchMemberMode) fx.finish_member(i);
        }
        fx.select_leader(false);
        fx.advance_step();
    }
}

} // namespace party_modes

namespace party_ladder {

ClimbInput FollowerActionStep(const Rules& rule, FollowerGuide guide) noexcept {
    if (guide.target_climbing) {
        const auto diff = static_cast<i64>(guide.self_height) - guide.target_height;
        const auto gap = diff < 0 ? -diff : diff;
        if (gap <= rule.follow_gap) return ClimbInput::None;
        return guide.target_height < guide.self_height ? ClimbInput::Down : ClimbInput::Up;
    }
    return guide.target_height < guide.self_height ? ClimbInput::JumpOff : ClimbInput::Up;
}

void GrabStep(Rules rule, const ClimbEffects& fx) {
    fx.request_anim(fx.facing() == Facing::West ? rule.grab_left_anim : rule.grab_right_anim);
}

void MountApproachBeginStep(const Rules& rule, const ClimbEffects& fx) {
    const u32 base = fx.prepare_walk(fx.span() + 2u);
    const u32 total = fx.set_timer((base * 2u) * (fx.span() + 1u));
    (void)fx.set_counter(total >> 1u);
    fx.request_anim(static_cast<u32>(fx.facing()) + rule.walk_anim_offset);
    fx.move();
    (void)fx.set_timer(fx.timer() - 1u);
}

bool MountApproachStep(Rules rule, const ClimbEffects& fx) {
    const u32 frames = fx.timer();
    bool ended = false;
    if (frames != 0u) {
        (void)fx.set_timer(frames - 1u);
        fx.move();
        if (fx.timer() == fx.counter()) fx.clear_palette();
    } else {
        ended = true;
        fx.request_anim(static_cast<u32>(fx.facing()));
        (void)fx.set_counter(rule.turn_frames);
    }
    fx.anim_loop();
    return ended;
}

bool MountTurnStep(Rules rule, const ClimbEffects& fx) {
    const u32 frames = fx.set_counter(fx.counter() - 1u);
    if (frames == 0u) {
        fx.request_anim(fx.facing() == Facing::East ? rule.dismount_left_anim : rule.dismount_right_anim);
        fx.flip_facing();
        return true;
    }
    static constexpr u32 kEastTurnAnimBase = 7u;
    if (fx.facing() == Facing::East)
        fx.request_anim(kEastTurnAnimBase - frames);
    else
        fx.request_anim(frames + 1u);
    (void)fx.set_timer(1u);
    return false;
}

bool MountTurnWaitStep(Rules rule, const ClimbEffects& fx) {
    if (!fx.anim_step_once()) return false;
    fx.request_anim(fx.facing() == Facing::West ? rule.turn_left_anim : rule.turn_right_anim);
    return true;
}

bool MountLowerStep(Rules rule, const ClimbEffects& fx) {
    const i32 z = fx.height();
    const i32 ground = fx.ahead_height();
    const i32 hold = fx.grip();
    bool landed = false;
    if (ground - hold < z) {
        (void)fx.shift_height(-fx.rise_step());
    } else {
        const i32 target = fx.ahead_height();
        (void)fx.set_height(target - fx.grip());
        fx.request_anim(fx.facing() == Facing::West ? rule.grab_left_anim : rule.grab_right_anim);
        landed = true;
    }
    if (fx.leader() && fx.can_scroll()) fx.scroll_advance(fx.height());
    if (fx.anim_frame_due()) (void)fx.anim_step_once();
    return landed;
}

void DismountBeginStep(Rules rule, const ClimbEffects& fx) {
    fx.clear_palette();
    fx.request_anim(fx.facing() == Facing::West ? rule.dismount_left_anim : rule.dismount_right_anim);
}

bool DismountRiseStep(Rules rule, const ClimbEffects& fx) {
    bool done = false;
    if (fx.height() < fx.ahead_height()) {
        (void)fx.shift_height(fx.rise_step());
    } else {
        (void)fx.set_height(fx.ahead_height());
        fx.request_anim(fx.facing() == Facing::West ? rule.turn_left_anim : rule.turn_right_anim);
        done = true;
    }
    if (fx.leader() && fx.can_scroll()) fx.scroll_advance(fx.height());
    if (fx.anim_frame_due()) (void)fx.anim_step_once();
    return done;
}

bool DismountExitBeginStep(const Rules& rule, const ClimbEffects& fx) {
    if (!fx.anim_step_once()) return false;
    const u32 base = fx.prepare_walk(fx.span() + 2u);
    const u32 total = fx.set_timer((base * 2u) * (fx.span() + 1u));
    (void)fx.set_counter(total >> 1u);
    fx.request_anim(static_cast<u32>(fx.facing()) + rule.walk_anim_offset);
    fx.move();
    (void)fx.set_timer(fx.timer() - 1u);
    return true;
}

bool DismountExitStep(Rules, const ClimbEffects& fx) {
    const u32 frames = fx.timer();
    if (frames == 0u) {
        fx.request_anim(static_cast<u32>(fx.facing()));
        fx.finish_exit();
        return true;
    }
    (void)fx.set_timer(frames - 1u);
    fx.move();
    if (fx.timer() == fx.counter()) fx.restore_palette();
    fx.anim_loop();
    return false;
}

void ClimbUpStep(Rules rule, const ClimbEffects& fx) {
    const i32 z = fx.shift_height(rule.step);
    const i32 ground = fx.ahead_height();
    const i32 hold = fx.grip();
    if (z >= ground - hold) fx.set_step(ClimbStep::Dismount);
    fx.anim_loop();
}

void ClimbDownStep(const Rules& rule, const ClimbEffects& fx) {
    const i32 z = fx.shift_height(-rule.step);
    const i32 ground = fx.floor_height();
    if (z < ground) {
        (void)fx.set_height(ground);
        fx.select_anim(static_cast<u32>(fx.facing()));
        fx.restore_palette();
        fx.leave_bottom();
    }
    fx.anim_loop();
}

void JumpOffStep(Rules rule, const ClimbEffects& fx) {
    fx.flip_facing();
    fx.request_anim(fx.facing() == Facing::East ? rule.jump_right_anim : rule.jump_left_anim);
    fx.restore_palette();
    fx.begin_jump_fall(rule.jump_gravity);
}

void AscendStep(Rules rule, Up step, const TransitEffects& fx) {
    switch (step) {
    case Up::Grab:
        fx.grab();
        fx.advance();
        break;
    case Up::Leave: {
        const i32 z = fx.shift(rule.step);
        if (z > fx.floor() + rule.span) fx.change_area();
        fx.animate();
        break;
    }
    case Up::Enter:
        fx.place(false, fx.floor() - rule.span, rule.reach);
        break;
    case Up::Fade:
        if (fx.fade(rule.fade)) fx.advance();
        break;
    case Up::Climb: {
        const i32 z = fx.shift(rule.step);
        const i32 floor = fx.target();
        if (z >= floor - fx.grip()) {
            fx.rise_begin();
            fx.advance();
        } else
            fx.animate();
        break;
    }
    case Up::Rise:
        if (fx.rise()) fx.advance();
        break;
    case Up::ExitBegin:
        if (fx.exit_begin()) fx.advance();
        break;
    case Up::Exit:
        if (fx.exit()) fx.clear_entry();
        break;
    }
}

void DescendEntryStep(Down step, const TransitEffects& fx) {
    const auto select = [&](Down next) { fx.select(static_cast<u32>(next)); };
    switch (step) {
    case Down::Begin:
        fx.begin();
        select(Down::Approach);
        break;
    case Down::Approach:
        if (fx.approach()) select(Down::Turn);
        break;
    case Down::Turn:
        if (fx.turn()) select(Down::Wait);
        break;
    case Down::Wait:
        if (fx.wait()) select(Down::Lower);
        break;
    case Down::Lower:
        if (fx.lower()) select(Down::Leave);
        break;
    default:
        break;
    }
}

void DescendTravelStep(Rules rule, Down step, const TransitEffects& fx) {
    switch (step) {
    case Down::Leave: {
        const i32 z = fx.shift(-rule.step);
        if (z < fx.target() - rule.span) fx.change_area();
        fx.animate();
        break;
    }
    case Down::Enter:
        fx.place(true, fx.floor() + rule.span, 0);
        break;
    case Down::Fade:
        if (fx.fade(rule.fade)) fx.advance();
        break;
    case Down::Descend: {
        const i32 z = fx.shift(-rule.step);
        if (z < fx.floor()) {
            fx.touch(fx.floor(), rule.frame_ticks);
            fx.select(static_cast<u32>(Down::Dismount));
        }
        fx.animate();
        break;
    }
    case Down::Dismount:
        if (!fx.frame_due()) break;
        if (fx.pose() == rule.frames) {
            fx.clear_entry();
            fx.release();
        } else
            fx.delay(rule.frame_ticks);
        break;
    default:
        break;
    }
}

void DescendStep(const Rules& rule, Down step, const TransitEffects& fx) {
    if (step <= Down::Lower) {
        DescendEntryStep(step, fx);
        return;
    }
    DescendTravelStep(rule, step, fx);
}

} // namespace party_ladder

} // namespace bof3
