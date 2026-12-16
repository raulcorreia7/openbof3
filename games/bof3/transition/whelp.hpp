#pragma once

#include <bof3/story_bindings.hpp>

#include "session_whelp.h"

namespace bof3::transition {

inline WhelpScene::Sequence whelp_sequence(WhelpSequence sequence) {
    using Sequence = WhelpScene::Sequence;
    switch (sequence) {
    case WHELP_AWAKENING:
        return Sequence::Awakening;
    case WHELP_ESCAPE:
        return Sequence::Escape;
    case WHELP_CAPTURE:
        return Sequence::Capture;
    case WHELP_BREAKOUT:
        return Sequence::Breakout;
    case WHELP_DOCK:
        return Sequence::Dock;
    case WHELP_RAILCAR:
        return Sequence::Railcar;
    }
    return Sequence::Awakening;
}

inline void publish_whelp(WhelpScene& scene) {
    scene.published = {static_cast<std::uint8_t>(scene.phase), static_cast<std::uint16_t>(scene.remaining),
                       scene.strength, true};
}

// Resolve the live cursor before choosing a room, quake sample or camera probe.
inline void prepare_whelp(const StoryBindings& controls, WhelpDispatch& frame) {
    auto& scene = *controls.whelp;
    const auto sequence = whelp_sequence(frame.sequence);
    const auto& last = scene.published;
    const bool entry = !last.active || scene.sequence != sequence;
    scene.sequence = sequence;
    if (entry || frame.phase != last.phase) scene.phase = frame.phase;
    if (entry || frame.timer != last.remaining) scene.remaining = frame.timer;
    if (entry || frame.strength != last.strength) scene.strength = static_cast<std::uint8_t>(frame.strength);
    frame.phase = scene.phase;
    frame.timer = scene.remaining;
    frame.strength = scene.strength;
    publish_whelp(scene);
}

// An area change or battle can suspend the caller. Never hold an EnTT
// reference across those providers or expose the next cursor prematurely.
inline bool commit_whelp(const StoryBindings& controls, WhelpSequence sequence, const WhelpUpdate& update) {
    auto& scene = *controls.whelp;
    if (!scene.published.active || scene.sequence != whelp_sequence(sequence)) return false;
    scene.phase = update.phase;
    scene.remaining = update.timer;
    scene.strength = static_cast<std::uint8_t>(update.strength);
    publish_whelp(scene);
    return true;
}

inline WhelpUpdate dispatch_whelp(const StoryBindings& controls, WhelpDispatch frame) {
    auto scene = *controls.whelp;
    // These two original predecrements wrap at 16 bits even on a zero timer.
    if (!scene.remaining && ((frame.sequence == WHELP_AWAKENING && scene.phase == WhelpScene::AwaitFlash) ||
                             (frame.sequence == WHELP_CAPTURE && scene.phase == 5 && frame.idle)))
        scene.remaining = 1u << 16;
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
