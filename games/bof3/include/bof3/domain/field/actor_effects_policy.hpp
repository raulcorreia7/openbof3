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

    [[nodiscard]] static constexpr i16 whole_cell(i32 fixed) noexcept { return actor_effects::whole_cell(fixed); }
    [[nodiscard]] static constexpr i32 wrap_add(i32 left, i32 right) noexcept {
        return actor_effects::wrap_add(left, right);
    }
    [[nodiscard]] static constexpr i32 wrap_sub(i32 left, i32 right) noexcept {
        return actor_effects::wrap_sub(left, right);
    }
    [[nodiscard]] static constexpr u16 wrap_add16(u16 left, u16 right) noexcept {
        return actor_effects::wrap_add16(left, right);
    }
    [[nodiscard]] static constexpr TossStage toss_stage_for(u8 mode) noexcept {
        return actor_effects::toss_stage_for(mode);
    }
    [[nodiscard]] static constexpr AnimOnceStage anim_once_stage_for(u8 mode) noexcept {
        return actor_effects::anim_once_stage_for(mode);
    }
    [[nodiscard]] static constexpr LinkedOffset apply_linked_offset(const LinkedOffsetState& state) noexcept {
        return actor_effects::apply_linked_offset(state);
    }

    template <class Callbacks> static void apply_toss_start(TossStartState state, const Callbacks& effects) {
        actor_effects::apply_toss_start(state, effects);
    }
    template <class Callbacks>
    static void apply_toss_launch(const Rules& table, const TossLaunchState& state, const Callbacks& effects) {
        actor_effects::apply_toss_launch(table, state, effects);
    }
    template <class Callbacks>
    static void apply_toss_fall(const Rules& table, TossFallState state, const Callbacks& effects) {
        actor_effects::apply_toss_fall(table, state, effects);
    }
    template <class Callbacks> static void apply_anim_once_start(AnimOnceStartState state, const Callbacks& effects) {
        actor_effects::apply_anim_once_start(state, effects);
    }
    template <class Callbacks> static void apply_anim_once_play(const Callbacks& effects) {
        actor_effects::apply_anim_once_play(effects);
    }

    void (*toss_start)(TossStartState, const TossStartEffects&) =
        [](TossStartState state, const TossStartEffects& effects) { apply_toss_start(state, effects); };
    void (*toss_launch)(const Rules&, const TossLaunchState&, const TossLaunchEffects&) =
        [](const Rules& table, const TossLaunchState& state, const TossLaunchEffects& effects) {
            apply_toss_launch(table, state, effects);
        };
    void (*toss_fall)(const Rules&, TossFallState, const TossFallEffects&) = [](const Rules& table, TossFallState state,
                                                                                const TossFallEffects& effects) {
        apply_toss_fall(table, state, effects);
    };
    void (*anim_once_start)(AnimOnceStartState, const AnimOnceStartEffects&) =
        [](AnimOnceStartState state, const AnimOnceStartEffects& effects) { apply_anim_once_start(state, effects); };
    void (*anim_once_play)(const AnimOncePlayEffects&) = [](const AnimOncePlayEffects& effects) {
        apply_anim_once_play(effects);
    };
    TossStage (*toss_stage)(u8) noexcept = [](u8 mode) noexcept { return toss_stage_for(mode); };
    AnimOnceStage (*anim_once_stage)(u8) noexcept = [](u8 mode) noexcept { return anim_once_stage_for(mode); };
    LinkedOffset (*linked_offset)(const LinkedOffsetState&) noexcept = [](const LinkedOffsetState& state) noexcept {
        return apply_linked_offset(state);
    };

    [[nodiscard]] bool valid() const noexcept {
        return toss_start && toss_launch && toss_fall && anim_once_start && anim_once_play && toss_stage &&
               anim_once_stage && linked_offset;
    }
};

} // namespace bof3
