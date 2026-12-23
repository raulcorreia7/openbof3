#include "childhood_chapters.hpp"

namespace bof3::story::childhood {

void ChildhoodChapters::Reset() noexcept {
    catacombs = {};
    tower_traps = {};
    rhapala = {};
    angel_tower = {};
}

bool ChildhoodChapters::OwnsChapter(u32 chapter) noexcept {
    return IsChildhoodChapter(chapter);
}

bool ChildhoodChapters::OwnsArea(u32 area_id) noexcept {
    return ChapterForArea(area_id).has_value();
}

Opt<ChapterId> ChildhoodChapters::ChapterForArea(u32 area_id) noexcept {
    if (IsManorArea(area_id)) return ChapterId::Manor;
    if (IsWyndiaArea(area_id)) return ChapterId::Wyndia;
    if (IsTowerArea(area_id)) return ChapterId::MomoTower;
    if (IsContestArea(area_id)) return ChapterId::Contest;
    if (IsRhapalaArea(area_id)) return ChapterId::Rhapala;
    if (IsAngelTowerArea(area_id)) return ChapterId::AngelTower;
    return {};
}

ChapterBeat ChildhoodChapters::Step(ChapterState& state, const StepInput& input) {
    u32 target = static_cast<u32>(state.chapter);
    if (!IsChildhoodChapter(target)) {
        const Opt<ChapterId> inferred = ChapterForArea(input.area_id != 0u ? input.area_id : state.area_id);
        if (!inferred.has_value()) {
            return {.chapter = state.chapter, .scene = state.scene, .sub_step = state.sub_step, .handled = false};
        }
        target = static_cast<u32>(*inferred);
        state.chapter = *inferred;
    }

    switch (static_cast<ChapterId>(target)) {
    case ChapterId::Manor:
        return StepManor(state, input);
    case ChapterId::Wyndia:
        return StepWyndia(state, catacombs, input);
    case ChapterId::MomoTower:
        return StepTower(state, tower_traps, input);
    case ChapterId::Contest:
        return StepContest(state, input);
    case ChapterId::Rhapala:
        return StepRhapala(state, rhapala, input);
    case ChapterId::AngelTower:
        return StepAngelTower(state, angel_tower, input);
    }
    return {.chapter = state.chapter, .scene = state.scene, .sub_step = state.sub_step, .handled = false};
}

ChapterBeat ChildhoodChapters::DispatchTrigger(ChapterState& state, u32 chapter, u32 area_id, u32 trigger_id) {
    if (!IsChildhoodChapter(chapter)) {
        return {.chapter = state.chapter, .scene = state.scene, .sub_step = state.sub_step, .handled = false};
    }
    state.chapter = static_cast<ChapterId>(chapter);
    if (area_id != 0u) state.area_id = area_id;
    return Step(state, {.area_id = state.area_id, .trigger_id = trigger_id});
}

ChapterBeat ChildhoodChapters::EvaluateFieldStep(ChapterState& state, u32 area_id, TriggerPhase phase, Vec2 position,
                                                 const TriggerContext& ctx) const {
    const u32 ch = static_cast<u32>(state.chapter);
    ChapterBeat beat{.chapter = state.chapter, .scene = state.scene, .sub_step = state.sub_step};
    if (!IsChildhoodChapter(ch)) return beat;
    const TriggerEffect effect = EvaluateTriggerPoint(ch, area_id, phase, position, ctx);
    ApplyTriggerEffect(state, effect, beat);
    return beat;
}

} // namespace bof3::story::childhood
