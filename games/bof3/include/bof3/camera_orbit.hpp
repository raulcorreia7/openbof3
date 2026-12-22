#pragma once

#include <bof3/types.hpp>

namespace bof3 {

// Angles and per-dispatch travel are measured in turns.
struct CameraOrbit {
    struct Range {
        f64 rest_pitch, upper_pitch;
        f64 lower_yaw, rest_yaw, upper_yaw;
        f64 step;
    };

    struct Input {
        bool easing{}, view{}, down{}, up{}, right{}, left{};
    };

    struct Effect {
        bool released{}, reset_pitch{}, reset_yaw{};
    };

    f64 pitch{}, yaw{};
    bool from_left{};

    [[nodiscard]] Effect Advance(const Range& range, Input input) noexcept {
        if (input.easing) return Ease(range);
        if (!input.view) {
            if (yaw != range.rest_yaw) from_left = yaw < range.rest_yaw;
            return {.released = true};
        }

        // Test each direction against the angle left by the preceding button.
        if (input.down && pitch > range.rest_pitch) pitch -= range.step;
        if (input.up && pitch < range.upper_pitch) pitch += range.step;
        if (input.right && yaw < range.upper_yaw) yaw += range.step;
        if (input.left && yaw > range.lower_yaw) yaw -= range.step;
        return {};
    }

private:
    // Travel a full step even across the target. Snap only on the next dispatch.
    Effect Ease(const Range& range) noexcept {
        Effect result;
        if (pitch > range.rest_pitch) {
            pitch -= range.step;
        } else {
            pitch = range.rest_pitch;
            result.reset_pitch = true;
        }
        if (yaw == range.rest_yaw) return result;
        if (from_left == (yaw < range.rest_yaw)) {
            yaw += from_left ? range.step : -range.step;
        } else {
            yaw = range.rest_yaw;
            result.reset_yaw = true;
        }
        return result;
    }
};

} // namespace bof3
