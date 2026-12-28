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
        void* ctx = nullptr;
        void (*begin)(void* ctx, u32 grade);
        i32 (*animation)(void* ctx);
        Approach (*approach)(void* ctx);
        void (*launch)(void* ctx, Flight);
        void (*travel)(void* ctx, bool drop, u32 ticks);
        void (*fall)(void* ctx);
        Height (*height)(void* ctx);
        void (*land)(void* ctx, i32 floor, bool hard);
        void (*animate)(void* ctx, bool respect_lock);
        i32 (*walk)(void* ctx);
        void (*release)(void* ctx);
    };

    void (*update)(Rules, Phase, u32, Effects) = [](Rules rule, Phase phase, u32 remaining, Effects effect) {
        switch (phase) {
        case Phase::Start:
            effect.begin(effect.ctx, rule.speed_grade);
            break;
        case Phase::Launch: {
            if (!effect.animation(effect.ctx)) return;
            const auto flight = effect.approach(effect.ctx);
            if (!flight.rate || flight.rate > rule.distance) return;
            const f64 speed = static_cast<f64>(flight.rate) * flight.size;
            const auto size = static_cast<i64>(flight.size);
            effect.launch(effect.ctx, {flight.x * speed, flight.y * speed, rule.lift * size, rule.gravity * size,
                                       rule.distance / flight.rate, flight.rate * Rules::kCameraSpeedPerRate});
            break;
        }
        case Phase::Travel:
            effect.travel(effect.ctx, !remaining, remaining ? remaining - 1 : 0);
            effect.animate(effect.ctx, false);
            break;
        case Phase::Fall: {
            effect.fall(effect.ctx);
            const auto height = effect.height(effect.ctx);
            if (height.position < height.floor) effect.land(effect.ctx, height.floor, height.speed < rule.hard_landing);
            effect.animate(effect.ctx, true);
            break;
        }
        case Phase::Land:
            if (effect.animation(effect.ctx) && !effect.walk(effect.ctx)) effect.release(effect.ctx);
            break;
        }
    };
};
} // namespace bof3
