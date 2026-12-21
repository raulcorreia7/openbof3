"""Play time, celerity and bonebreak countdown rules gated by the scene camera request."""

from . import MODE, Projection, bridge, remove_handlers


def install(out: Projection) -> None:
    path = f"{MODE}/game_clock.c"
    text = out.current(path)
    if "session_play_clock" in text:
        raise ValueError(f"play clock source is already projected in {path}")

    camera = "MATCH void Game_CameraOrbitByPad("
    if text.count(camera) != 1 or text.count("MATCH void Game_SceneCameraUpdate(") != 1:
        raise ValueError(f"scene camera projection is missing in {path}")

    handler = "void Game_UpdateClock"
    if text.count(f"MATCH {handler}(") != 1:
        raise ValueError(f"unexpected play clock definition in {path}")

    orbit = text.index(camera)
    camera_text = text[orbit:]
    if text[:orbit].count("MATCH ") != 1:
        raise ValueError(f"unexpected providers before the camera in {path}")

    text = remove_handlers(text, handler)
    if text[text.index(camera) :] != camera_text or text.count(
        "MATCH "
    ) != camera_text.count("MATCH "):
        raise ValueError(f"play clock projection changed the camera in {path}")

    body = bridge("play_clock.inc")
    if (
        body.count('#include "session_play_clock.h"') != 1
        or body.count("MATCH void Game_UpdateClock(") != 1
    ):
        raise ValueError("unexpected play clock bridge")
    out.headers(MODE, "session_play_clock.h")
    out.files[path] = text + "\n" + body
