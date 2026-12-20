#pragma once

#include <cstdint>

namespace bof3 {

// All scripted encounters share entry. Whelp battles install a separate hook per pair.
// A reprisal swaps the active and target records between its two callbacks.
struct ScriptedBattle {
    enum class Phase : std::uint8_t {
        Idle,
        Entering,
        Dragon,
        Armed,
        Casting,
        Breath,
        Captured,
        Waiting,
        Fallen,
        Cleared,
        Defeated
    };
    enum class Moment : std::uint8_t { Begin, Reset, BeforeSwap, AfterSwap, Action, Tick, TurnEnd, End };
    enum class Pair : std::uint8_t { GaryMogu, MinerEngineer, EngineerForeman, MinerForeman, WorkerOperator };

    struct ScriptPosition {
        unsigned step{}, sub_step{};
    };
    struct Event {
        Moment moment{};
        Pair pair{};
        unsigned encounter{}, options{};
        bool reprisal{}, targets_leader{}, armed{}, leader_breath{}, knocked_out{}, defeat{};
        ScriptPosition current{};
        unsigned countdown{};
    };

    struct Rules {
        unsigned charred_hp{1};
        ScriptPosition defeat{6, 50};
        unsigned escape_defeat{50};
        unsigned miners_order{7}, engineer_order{8};
        unsigned capture_delay{60}, capture_order{2}, capture_loss_order{6}, capture_music{4};
    } rules;

    Phase phase{};
    ScriptPosition resume{};
    unsigned encounter{}, options{};
    bool surprise{};
    unsigned scene_order{}, countdown{};
    bool restore_scene_party{};

    // Return only changes for this dispatch. A previously armed reprisal must
    // survive other actions, but the live script can clear it before the swap.
    [[nodiscard]] bool advance(Event event) noexcept {
        switch (event.moment) {
        case Moment::Begin:
            phase = Phase::Entering;
            encounter = event.encounter;
            options = event.options;
            surprise = false;
            resume = {};
            scene_order = 0;
            countdown = 0;
            restore_scene_party = false;
            break;
        case Moment::Reset:
            phase = Phase::Dragon;
            break;
        case Moment::BeforeSwap:
            if (!event.reprisal || !event.targets_leader) return false;
            phase = Phase::Armed;
            break;
        case Moment::AfterSwap:
            if (!event.armed) return false;
            phase = Phase::Casting;
            break;
        case Moment::Action:
            if (!event.leader_breath) return false;
            if (event.pair == Pair::WorkerOperator) {
                phase = Phase::Captured;
                countdown = rules.capture_delay;
            } else {
                phase = Phase::Breath;
            }
            break;
        case Moment::Tick:
            if (event.pair == Pair::GaryMogu || !event.knocked_out) return false;
            phase = Phase::Fallen;
            break;
        case Moment::TurnEnd:
            // Count callbacks only. A reserved voice can defer the end of a round.
            if (event.pair != Pair::WorkerOperator || !event.countdown) return false;
            phase = Phase::Waiting;
            countdown = event.countdown - 1;
            break;
        case Moment::End:
            phase = event.defeat ? Phase::Defeated : Phase::Cleared;
            restore_scene_party = event.defeat && event.pair != Pair::GaryMogu && event.pair != Pair::WorkerOperator;
            if (event.pair == Pair::WorkerOperator) {
                scene_order = event.defeat ? rules.capture_loss_order : rules.capture_order;
            }
            if (restore_scene_party) {
                scene_order = event.pair == Pair::EngineerForeman ? rules.engineer_order : rules.miners_order;
                resume = {event.current.step, rules.escape_defeat};
            } else {
                resume = event.defeat ? rules.defeat : ScriptPosition{event.current.step, event.current.sub_step + 1};
            }
            break;
        }
        return true;
    }
};

} // namespace bof3
