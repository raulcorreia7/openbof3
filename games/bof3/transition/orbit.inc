#include "session_orbit.h"

// The transform angle may carry an area-specific bias. Preserve it until each axis snaps.
static void session_camera_orbit(int easing) {
    const u16 held = g_PadStates[0].held;
    const OrbitInput input = {
        g_AreaCameraAngle.vx, g_AreaCameraAngle.vz, g_SysThreads[0].tail.game_entry.pad_29[0],
        easing, held & g_InputMasks[FIELD_INPUT_VIEW], held & PADLdown, held & PADLup, held & PADLright, held & PADLleft,
        ONE, AREA_CAMERA_STEP, -DEG(60), -DEG(40), DEG(15), ANGLE_45, DEG(75)
    };
    const OrbitUpdate step = session_orbit(input);
    g_AreaCameraAngle.vx = (s16)step.pitch;
    g_AreaCameraAngle.vz = (s16)step.yaw;
    g_CameraOrbitAngle.vx = (s16)(step.reset_pitch ? step.pitch : g_CameraOrbitAngle.vx + step.pitch - input.pitch);
    g_CameraOrbitAngleZ = (u16)(step.reset_yaw ? step.yaw : g_CameraOrbitAngleZ + step.yaw - input.yaw);
    if (step.released) {
        g_SysThreads[0].tail.game_entry.pad_29[0] = (u8)step.from_left;
        ++g_GameEntrySubstate;
    }
}

MATCH void Game_CameraOrbitByPad(void) {
    session_camera_orbit(0);
}

MATCH void Game_EaseCameraToRest(void) {
    session_camera_orbit(1);
}

// Scene dispatch may change the next phase. Complete only the phase that started the frame.
MATCH void Game_SceneCameraUpdate(void) {
    const u16 phase = g_GameEntrySubstate;
    switch (phase) {
        case GAME_SCENE_CAMERA_STEP_RUN: Area_SceneDispatch(); break;
        case GAME_SCENE_CAMERA_STEP_ORBIT: Game_CameraOrbitByPad(); break;
        case GAME_SCENE_CAMERA_STEP_END: Game_EaseCameraToRest(); break;
        default: return;
    }
    Game_RunSceneFrame();
    if (phase == GAME_SCENE_CAMERA_STEP_RUN && g_GameRequest == GAME_REQUEST_IDLE) {
        g_GameMode = GAME_MODE_FIELD;
    }
    if (phase == GAME_SCENE_CAMERA_STEP_END && g_AreaCameraAngle.vx == -DEG(60) && g_AreaCameraAngle.vz == ANGLE_45) {
        g_GameEntrySubstate = GAME_SCENE_CAMERA_STEP_RUN;
    }
}
