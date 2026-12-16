#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int pitch, yaw, from_left;
    int easing, view, down, up, right, left;
    int turn, step, rest_pitch, upper_pitch, lower_yaw, rest_yaw, upper_yaw;
} OrbitInput;

typedef struct {
    int pitch, yaw, from_left;
    int released, reset_pitch, reset_yaw;
} OrbitUpdate;

OrbitUpdate session_orbit(OrbitInput input);

#ifdef __cplusplus
}
#endif
