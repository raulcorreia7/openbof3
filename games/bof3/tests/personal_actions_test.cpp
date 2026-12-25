#include <bof3/systems/party/personal_actions.hpp>
#include <bof3/assets/schema/types.hpp>

#include <doctest/doctest.h>

namespace {

using namespace bof3;

TEST_CASE("PersonalActionRules route profiles and turn decisions match retail character forms") {
    // Child Nina is the sole form turning between UP(1) and LEFT(7).
    const auto nina_child = PersonalActionRules::RouteProfile(CharacterForm::NinaChild);
    CHECK(nina_child.kind == FieldTurnKind::Turn);
    CHECK(nina_child.facing_back == PersonalActionRules::kFacingUp);
    CHECK(nina_child.facing_away == PersonalActionRules::kFacingLeft);
    CHECK(nina_child.script40_facing == PersonalActionRules::kFacingUp);
    CHECK(nina_child.script41_facing == PersonalActionRules::kFacingLeft);
    CHECK(nina_child.finish == FieldTurnFinish::EndRoute);

    // Peco loops animation on route completion rather than ending route.
    const auto peco = PersonalActionRules::RouteProfile(CharacterForm::Peco);
    CHECK(peco.finish == FieldTurnFinish::LoopAnimation);

    // Adult Ryu cancels idle route inside Myria Station.
    const auto myria = PersonalActionRules::StartRouteTurn(CharacterForm::RyuAdult, 3,
                                                           PersonalActionRules::kScenarioMyriaStation, false, 3, false);
    CHECK(myria.clear_mode);
    const auto outside = PersonalActionRules::StartRouteTurn(CharacterForm::RyuAdult, 4, 14, false, 3, false);
    CHECK_FALSE(outside.clear_mode);
    CHECK(outside.target_facing == PersonalActionRules::kFacingRight);

    // Child Ryu picks 0x50 / 0x52 solo outside shops once Cedar Woods flag 0x16 is set.
    const auto solo_right = PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 3, 1, true, 1, false);
    CHECK(solo_right.target_facing == PersonalActionRules::kFacingRight);
    CHECK(solo_right.arrival_script == 0x50);
    const auto solo_tie = PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 4, 1, true, 1, false);
    CHECK(solo_tie.target_facing == PersonalActionRules::kFacingDown);
    CHECK(solo_tie.arrival_script == 0x52);
    const auto in_shop = PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 4, 1, true, 1, true);
    CHECK(in_shop.target_facing == PersonalActionRules::kFacingRight);
    CHECK(in_shop.arrival_script == 0x40);
    const auto pre_flag = PersonalActionRules::StartRouteTurn(CharacterForm::RyuChild, 3, 1, false, 1, false);
    CHECK(pre_flag.target_facing == PersonalActionRules::kFacingDown);
    CHECK(pre_flag.arrival_script == 0x41);

    // Arrival on 0x50 begins script with code 2; other scripts select directly.
    const auto begin50 = PersonalActionRules::AdvanceRouteTurn(CharacterForm::RyuChild, 3, 3, 2, 1, 0x50);
    CHECK(begin50.action == PersonalActionRules::TurnAction::BeginScript);
    CHECK(begin50.script == 0x50);
    CHECK(begin50.begin_code == 2);
    CHECK(begin50.advance_step);

    const auto select52 = PersonalActionRules::AdvanceRouteTurn(CharacterForm::RyuChild, 5, 5, 2, 1, 0x52);
    CHECK(select52.action == PersonalActionRules::TurnAction::SelectScript);
    CHECK(select52.script == 0x52);
    CHECK(select52.advance_step);

    // Timer countdown wraps cleanly and rotates by turn_delta mod 8.
    const auto wait_tick = PersonalActionRules::AdvanceRouteTurn(CharacterForm::Garr, 0, 3, 2, 1, 0);
    CHECK(wait_tick.action == PersonalActionRules::TurnAction::Wait);
    CHECK(wait_tick.timer == 1);
    const auto rot_tick = PersonalActionRules::AdvanceRouteTurn(CharacterForm::Garr, 0, 3, 1, -1, 0);
    CHECK(rot_tick.action == PersonalActionRules::TurnAction::Rotate);
    CHECK(rot_tick.direction == 7);
    CHECK(rot_tick.timer == 2);
}

TEST_CASE("PersonalActionRules personal-action profiles and cell/RNG classifiers match retail rules") {
    const auto ryu_child = PersonalActionRules::ActionProfile(CharacterForm::RyuChild);
    CHECK(ryu_child.kind == PersonalActionKind::WalkInteract);
    CHECK(ryu_child.cue_scale == 10);
    CHECK_FALSE(ryu_child.adult_height_check);

    const auto ryu_adult = PersonalActionRules::ActionProfile(CharacterForm::RyuAdult);
    CHECK(ryu_adult.kind == PersonalActionKind::WalkInteract);
    CHECK(ryu_adult.cue_scale == 20);
    CHECK(ryu_adult.adult_height_check);

    const auto teepo = PersonalActionRules::ActionProfile(CharacterForm::Teepo);
    CHECK(teepo.kind == PersonalActionKind::PersonalKick);
    CHECK(teepo.windup_ticks == 8);
    CHECK_FALSE(teepo.has_cue);
    CHECK_FALSE(teepo.has_clearance_check);
    CHECK_FALSE(teepo.clear_rotation_on_unused);

    const auto peco = PersonalActionRules::ActionProfile(CharacterForm::Peco);
    CHECK(peco.kind == PersonalActionKind::PersonalKick);
    CHECK(peco.windup_ticks == 11);
    CHECK(peco.has_cue);
    CHECK(peco.has_clearance_check);
    CHECK(peco.clear_rotation_on_unused);

    // Kick cell classification covers 0xF0, 0xF1, 0xF4 (debris) and 0xF6, 0xF7 (berry tree).
    for (bof3::i32 cell = 0; cell < 256; ++cell) {
        const auto kind = PersonalActionRules::ClassifyKickCell(cell);
        if (cell == 0xF0 || cell == 0xF1 || cell == 0xF4) {
            CHECK(kind == PersonalActionRules::KickCellKind::Debris);
            CHECK(PersonalActionRules::CellBlocksKick(cell));
        } else if (cell == 0xF6 || cell == 0xF7) {
            CHECK(kind == PersonalActionRules::KickCellKind::BerryTree);
            CHECK(PersonalActionRules::CellBlocksKick(cell));
        } else {
            CHECK(kind == PersonalActionRules::KickCellKind::None);
            CHECK_FALSE(PersonalActionRules::CellBlocksKick(cell));
        }
    }

    // Berry roll thresholds: [0..6] berries, [7..11] empty, [12..15] caterpillar.
    for (bof3::u32 roll = 0; roll < 16; ++roll) {
        const auto outcome = PersonalActionRules::KickBerryOutcome(roll);
        if (roll < 7) {
            CHECK(outcome == PersonalActionRules::BerryOutcome::Berries);
        } else if (roll < 12) {
            CHECK(outcome == PersonalActionRules::BerryOutcome::Empty);
        } else {
            CHECK(outcome == PersonalActionRules::BerryOutcome::Caterpillar);
        }
    }

    CHECK_FALSE(PersonalActionRules::KickDebrisBonus(5));
    CHECK(PersonalActionRules::KickDebrisBonus(6));
    CHECK(PersonalActionRules::KickDebrisBonus(7));

    CHECK(PersonalActionRules::MakeSpawnParams(false).z_offset == 0x100);
    CHECK(PersonalActionRules::MakeSpawnParams(false).link == 0);
    CHECK(PersonalActionRules::MakeSpawnParams(true).z_offset == 0x200);
    CHECK(PersonalActionRules::MakeSpawnParams(true).link == 1);
}

} // namespace
