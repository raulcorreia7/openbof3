#pragma once

#include <cstdint>

namespace bof3 {

// All scripted encounters share entry. Whelp battles install a separate hook per pair.
// A reprisal swaps the active and target records between its two callbacks.
struct ScriptedBattle {
    enum class Phase : std::uint8_t { Idle, Entering, Dragon, Armed, Casting, Breath, Fallen, Cleared, Defeated };
    enum class Moment : std::uint8_t { Begin, Reset, BeforeSwap, AfterSwap, Action, Tick, End };
    enum class Pair : std::uint8_t { GaryMogu, MinerEngineer, EngineerForeman, MinerForeman };

    struct ScriptPosition {
        unsigned step{}, sub_step{};
    };
    struct Event {
        Moment moment;
        Pair pair{};
        unsigned encounter{}, options{};
        bool reprisal{}, targets_leader{}, armed{}, leader_breath{}, knocked_out{}, defeat{};
        ScriptPosition current{};
    };

    struct Rules {
        unsigned charred_hp{1};
        ScriptPosition defeat{6, 50};
        unsigned escape_defeat{50};
        unsigned miners_order{7}, engineer_order{8};
    } rules;

    Phase phase{};
    ScriptPosition resume{};
    unsigned encounter{}, options{};
    bool surprise{};
    unsigned scene_order{};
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
            phase = Phase::Breath;
            break;
        case Moment::Tick:
            if (event.pair == Pair::GaryMogu || !event.knocked_out) return false;
            phase = Phase::Fallen;
            break;
        case Moment::End:
            phase = event.defeat ? Phase::Defeated : Phase::Cleared;
            restore_scene_party = event.defeat && event.pair != Pair::GaryMogu;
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
