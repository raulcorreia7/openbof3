#pragma once

#include <cstdint>

namespace bof3 {

// Launch moves immediately. The first stationary travel frame still animates
// before the ground is sampled on the next tick.
struct PartyJump {
    enum class Phase : std::uint8_t { Start, Launch, Travel, Fall, Land };
    struct Rules {
        unsigned speed_grade{3}, distance{32};
        int lift{64}, gravity{-8}, hard_landing{-128};
    } rules;
    struct Approach {
        double x, y;
        unsigned rate, size;
    };
    struct Flight {
        double dx, dy;
        std::int64_t rise, gravity;
        unsigned ticks, camera_speed;
    };
    struct Height {
        int position, floor, speed;
    };
    struct Effects {
        void (*begin)(unsigned grade);
        int (*animation)();
        Approach (*approach)();
        void (*launch)(Flight);
        void (*travel)(bool drop, unsigned ticks);
        void (*fall)();
        Height (*height)();
        void (*land)(int floor, bool hard);
        void (*animate)(bool respect_lock);
        int (*walk)();
        void (*release)();
    };

    void (*update)(Rules, Phase, unsigned, Effects) = [](Rules rule, Phase phase, unsigned remaining, Effects effect) {
        switch (phase) {
        case Phase::Start:
            effect.begin(rule.speed_grade);
            break;
        case Phase::Launch: {
            if (!effect.animation()) return;
            const auto flight = effect.approach();
            if (!flight.rate || flight.rate > rule.distance) return;
            const double speed = static_cast<double>(flight.rate) * flight.size;
            const auto size = static_cast<std::int64_t>(flight.size);
            effect.launch({flight.x * speed, flight.y * speed, rule.lift * size, rule.gravity * size,
                           rule.distance / flight.rate, flight.rate * 8});
            break;
        }
        case Phase::Travel:
            effect.travel(!remaining, remaining ? remaining - 1 : 0);
            effect.animate(false);
            break;
        case Phase::Fall: {
            effect.fall();
            const auto height = effect.height();
            if (height.position < height.floor) effect.land(height.floor, height.speed < rule.hard_landing);
            effect.animate(true);
            break;
        }
        case Phase::Land:
            if (effect.animation() && !effect.walk()) effect.release();
            break;
        }
    };
};
} // namespace bof3
