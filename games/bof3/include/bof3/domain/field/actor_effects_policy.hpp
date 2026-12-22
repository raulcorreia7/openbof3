#pragma once

#include <bof3/domain/field/actor_anim_once.hpp>
#include <bof3/domain/field/actor_toss.hpp>
#include <bof3/types.hpp>

namespace bof3 {

// Field actor toss and one-shot animation task rules. Decisions live in this
// policy; the transition bridge performs the packed reads and writes.
struct ActorEffects {
    using Arc = actor_effects::Arc;
    using Rules = actor_effects::Rules;
    using TossStage = actor_effects::TossStage;
    using AnimOnceStage = actor_effects::AnimOnceStage;
    using LinkedOffsetState = actor_effects::LinkedOffsetState;
    using LinkedOffset = actor_effects::LinkedOffset;
    using TossStartState = actor_effects::TossStartState;
    using Position = actor_effects::Position;
    using TossStartEffects = actor_effects::TossStartEffects;
    using TossLaunchState = actor_effects::TossLaunchState;
    using TossLaunchEffects = actor_effects::TossLaunchEffects;
    using TossFallState = actor_effects::TossFallState;
    using Motion = actor_effects::Motion;
    using TossFallEffects = actor_effects::TossFallEffects;
    using AnimOnceStartState = actor_effects::AnimOnceStartState;
    using AnimOnceStartEffects = actor_effects::AnimOnceStartEffects;
    using AnimOncePlayStatus = actor_effects::AnimOncePlayStatus;
    using AnimOncePlayEffects = actor_effects::AnimOncePlayEffects;

    static constexpr u8 kActorInUseFlag = actor_effects::kActorInUseFlag;

    Rules rules{};

    [[nodiscard]] static constexpr i16 WholeCell(i32 fixed) noexcept { return actor_effects::WholeCell(fixed); }
    [[nodiscard]] static constexpr i32 WrapAdd(i32 left, i32 right) noexcept {
        return actor_effects::WrapAdd(left, right);
    }
    [[nodiscard]] static constexpr i32 WrapSub(i32 left, i32 right) noexcept {
        return actor_effects::WrapSub(left, right);
    }
    [[nodiscard]] static constexpr u16 WrapAdd16(u16 left, u16 right) noexcept {
        return actor_effects::WrapAdd16(left, right);
    }
    [[nodiscard]] static constexpr TossStage TossStageFor(u8 mode) noexcept {
        return actor_effects::TossStageFor(mode);
    }
    [[nodiscard]] static constexpr AnimOnceStage AnimOnceStageFor(u8 mode) noexcept {
        return actor_effects::AnimOnceStageFor(mode);
    }
    [[nodiscard]] static constexpr LinkedOffset ApplyLinkedOffset(const LinkedOffsetState& state) noexcept {
        return actor_effects::ApplyLinkedOffset(state);
    }

    template <class Callbacks> static void ApplyTossStart(TossStartState state, const Callbacks& effects) {
        actor_effects::ApplyTossStart(state, effects);
    }
    template <class Callbacks>
    static void ApplyTossLaunch(const Rules& table, const TossLaunchState& state, const Callbacks& effects) {
        actor_effects::ApplyTossLaunch(table, state, effects);
    }
    template <class Callbacks>
    static void ApplyTossFall(const Rules& table, TossFallState state, const Callbacks& effects) {
        actor_effects::ApplyTossFall(table, state, effects);
    }
    template <class Callbacks> static void ApplyAnimOnceStart(AnimOnceStartState state, const Callbacks& effects) {
        actor_effects::ApplyAnimOnceStart(state, effects);
    }
    template <class Callbacks> static void ApplyAnimOncePlay(const Callbacks& effects) {
        actor_effects::ApplyAnimOncePlay(effects);
    }

    void (*toss_start)(TossStartState, const TossStartEffects&) =
        [](TossStartState state, const TossStartEffects& effects) { ApplyTossStart(state, effects); };
    void (*toss_launch)(const Rules&, const TossLaunchState&, const TossLaunchEffects&) =
        [](const Rules& table, const TossLaunchState& state, const TossLaunchEffects& effects) {
            ApplyTossLaunch(table, state, effects);
        };
    void (*toss_fall)(const Rules&, TossFallState, const TossFallEffects&) = [](const Rules& table, TossFallState state,
                                                                                const TossFallEffects& effects) {
        ApplyTossFall(table, state, effects);
    };
    void (*anim_once_start)(AnimOnceStartState, const AnimOnceStartEffects&) =
        [](AnimOnceStartState state, const AnimOnceStartEffects& effects) { ApplyAnimOnceStart(state, effects); };
    void (*anim_once_play)(const AnimOncePlayEffects&) = [](const AnimOncePlayEffects& effects) {
        ApplyAnimOncePlay(effects);
    };
    TossStage (*toss_stage)(u8) noexcept = [](u8 mode) noexcept { return TossStageFor(mode); };
    AnimOnceStage (*anim_once_stage)(u8) noexcept = [](u8 mode) noexcept { return AnimOnceStageFor(mode); };
    LinkedOffset (*linked_offset)(const LinkedOffsetState&) noexcept = [](const LinkedOffsetState& state) noexcept {
        return ApplyLinkedOffset(state);
    };

    [[nodiscard]] bool Valid() const noexcept {
        return toss_start && toss_launch && toss_fall && anim_once_start && anim_once_play && toss_stage &&
               anim_once_stage && linked_offset;
    }
};

} // namespace bof3
