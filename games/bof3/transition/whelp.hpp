#pragma once

#include <bof3/session.hpp>

#include "session_whelp.h"

namespace bof3::transition {

inline WhelpUpdate dispatch_whelp(const SessionControls& controls, WhelpDispatch frame) {
    auto& scene = *controls.whelp;
    using Sequence = WhelpScene::Sequence;
    constexpr Sequence sequences[]{Sequence::Awakening, Sequence::Escape, Sequence::Capture,
                                   Sequence::Breakout,  Sequence::Dock,   Sequence::Railcar};
    const auto sequence = sequences[frame.sequence];
    // Saves, room loads and battle returns can replace the active script.
    if (scene.sequence != sequence || scene.phase != frame.phase || scene.remaining != frame.timer ||
        scene.strength != frame.strength)
        scene = {sequence, frame.phase, frame.timer, static_cast<std::uint8_t>(frame.strength)};
    const bool rolled = scene.needs_roll(frame.frame);
    const WhelpScene::Input input{frame.request,
                                  frame.room_step,
                                  frame.blocked != 0,
                                  frame.idle != 0,
                                  scene.needs_music(frame.request) && frame.ready(),
                                  frame.quake,
                                  rolled ? frame.roll() : 0u};
    const auto result = controls.advance_whelp(scene, input, rolled);
    WhelpUpdate view{};
    view.phase = scene.phase;
    view.timer = scene.remaining;
    view.strength = scene.strength;
    view.signal = result.signal;
    view.rattle = result.rattle;
    view.height = result.height;
    view.focus = result.focus;
    view.shake = result.shake;
    view.request_delta = result.request_delta;
    using enum WhelpScene::Action;
    switch (result.action) {
    case Wait:
        break;
    case Begin:
        view.begin = true;
        break;
    case ResetCamera:
        view.reset_camera = true;
        break;
    case Spawn:
        view.spawn = true;
        break;
    case WhiteOut:
        view.white_out = true;
        break;
    case HideArea:
        view.hide = true;
        break;
    case Stream:
        view.stream = true;
        break;
    case EnterMine:
        view.enter = true;
        break;
    case PlayMusic:
        view.music = true;
        break;
    case GaryAndMogu:
        view.battle = 1;
        break;
    case FreeParty:
        view.party = 6;
        break;
    case MeetEngineer:
        view.party = 3;
        break;
    case MeetForeman:
        view.party = 4;
        break;
    case MeetMiners:
        view.party = 5;
        break;
    case FightEngineer:
        view.battle = 4;
        break;
    case FightForeman:
        view.battle = 5;
        break;
    case FightMiners:
        view.battle = 6;
        break;
    case Resume:
        view.resume = true;
        break;
    case Leave:
        view.leave = true;
        break;
    case OpenRoute:
        view.train = TRAIN_ROUTE;
        break;
    case WorkerAndOperator:
        view.train = TRAIN_BATTLE;
        break;
    case CaptureMessage:
        view.train = TRAIN_MESSAGE;
        break;
    case FocusCage:
        view.train = TRAIN_FOCUS;
        break;
    case Hoist:
        view.train = TRAIN_HOIST;
        break;
    case Pan:
        view.train = TRAIN_PAN;
        break;
    case RestoreMusic:
        view.train = TRAIN_MUSIC;
        break;
    case EnterDock:
        view.train = TRAIN_DOCK;
        break;
    case Breakout:
        view.train = TRAIN_BREAKOUT;
        break;
    case LeaveDock:
        view.train = TRAIN_LEAVE_DOCK;
        break;
    case Approach:
        view.train = TRAIN_APPROACH;
        break;
    case Board:
        view.train = TRAIN_BOARD;
        break;
    }
    return view;
}
} // namespace bof3::transition
