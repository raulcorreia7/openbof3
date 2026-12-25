#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3 {

// Launch moves immediately. The first stationary travel frame still animates
// before the ground is sampled on the next tick.
struct PartyJump {
    enum class Phase : u8 { Start, Launch, Travel, Fall, Land };
    struct Rules {
        static constexpr u32 kDefaultSpeedGrade = 3u;
        static constexpr u32 kDefaultDistance = 32u;
        static constexpr i32 kDefaultLift = 64;
        static constexpr i32 kDefaultGravity = -8;
        static constexpr i32 kDefaultHardLanding = -128;
        static constexpr u32 kCameraSpeedPerRate = 8u;
        u32 speed_grade{kDefaultSpeedGrade}, distance{kDefaultDistance};
        i32 lift{kDefaultLift}, gravity{kDefaultGravity}, hard_landing{kDefaultHardLanding};
    } rules;
    struct Approach {
        f64 x, y;
        u32 rate, size;
    };
    struct Flight {
        f64 dx, dy;
        i64 rise, gravity;
        u32 ticks, camera_speed;
    };
    struct Height {
        i32 position, floor, speed;
    };
    struct Effects {
        void (*begin)(u32 grade);
        i32 (*animation)();
        Approach (*approach)();
        void (*launch)(Flight);
        void (*travel)(bool drop, u32 ticks);
        void (*fall)();
        Height (*height)();
        void (*land)(i32 floor, bool hard);
        void (*animate)(bool respect_lock);
        i32 (*walk)();
        void (*release)();
    };

    void (*update)(Rules, Phase, u32, Effects) = [](Rules rule, Phase phase, u32 remaining, Effects effect) {
        switch (phase) {
        case Phase::Start:
            effect.begin(rule.speed_grade);
            break;
        case Phase::Launch: {
            if (!effect.animation()) return;
            const auto flight = effect.approach();
            if (!flight.rate || flight.rate > rule.distance) return;
            const f64 speed = static_cast<f64>(flight.rate) * flight.size;
            const auto size = static_cast<i64>(flight.size);
            effect.launch({flight.x * speed, flight.y * speed, rule.lift * size, rule.gravity * size,
                           rule.distance / flight.rate, flight.rate * Rules::kCameraSpeedPerRate});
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
