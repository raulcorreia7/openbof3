#include "late_adult_chapters.hpp"

namespace bof3::story::late_adult {
namespace {

LateAdultChapter NextChapter(LateAdultChapter current) noexcept {
    switch (current) {
    case LateAdultChapter::Factory:
        return LateAdultChapter::Dragnier;
    case LateAdultChapter::Dragnier:
        return LateAdultChapter::Desert;
    case LateAdultChapter::Desert:
        return LateAdultChapter::CaerXhan;
    case LateAdultChapter::CaerXhan:
        return LateAdultChapter::MyriaStation;
    case LateAdultChapter::MyriaStation:
        return LateAdultChapter::Finale;
    case LateAdultChapter::Finale:
        return LateAdultChapter::Finale;
    }
    return LateAdultChapter::Finale;
}

ChapterStatus StepActiveChapter(LateAdultProgress& state, const ChapterCallbacks& cb) noexcept {
    switch (state.chapter) {
    case LateAdultChapter::Factory:
        return FactoryChapter::Step(state.factory, state.ctx, cb);
    case LateAdultChapter::Dragnier:
        return DragnierChapter::Step(state.dragnier, state.ctx, cb);
    case LateAdultChapter::Desert:
        return DesertChapter::Step(state.desert, state.ctx, cb);
    case LateAdultChapter::CaerXhan:
        return CaerXhanChapter::Step(state.caer_xhan, state.ctx, cb);
    case LateAdultChapter::MyriaStation:
        return MyriaStationChapter::Step(state.myria_station, state.ctx, cb);
    case LateAdultChapter::Finale:
        return FinaleChapter::Step(state.finale, state.ctx, cb);
    }
    return ChapterStatus::Running;
}

} // namespace

void LateAdultChapters::Reset(LateAdultProgress& state, LateAdultChapter start, u32 credit_line_count) noexcept {
    state = {};
    state.chapter = start;
    FactoryChapter::Reset(state.factory);
    DragnierChapter::Reset(state.dragnier);
    DesertChapter::Reset(state.desert);
    CaerXhanChapter::Reset(state.caer_xhan);
    MyriaStationChapter::Reset(state.myria_station);
    FinaleChapter::Reset(state.finale, credit_line_count);
}

void LateAdultChapters::AdvanceTo(LateAdultProgress& state, LateAdultChapter next) noexcept {
    state.chapter = next;
    state.ctx.cursor = {};
    state.ctx.vars.ClearAll();
    state.ctx.flags.ResetChapter();
    state.ctx.script_active = false;
    if (next == LateAdultChapter::Finale) {
        state.requested_mode = GameMode::Field;
    }
}

bool LateAdultChapters::HandleAreaEntry(LateAdultProgress& state, const ChapterCallbacks& cb, u16 area_id,
                                        u8 cell_type) noexcept {
    switch (state.chapter) {
    case LateAdultChapter::Factory:
        return FactoryChapter::HandleAreaEntry(state.factory, state.ctx, cb, area_id, cell_type);
    case LateAdultChapter::Dragnier:
        return DragnierChapter::HandleAreaEntry(state.dragnier, state.ctx, cb, area_id);
    case LateAdultChapter::Desert:
        return DesertChapter::HandleAreaEntry(state.desert, state.ctx, cb, area_id);
    case LateAdultChapter::CaerXhan:
        return CaerXhanChapter::HandleAreaEntry(state.caer_xhan, state.ctx, cb, area_id);
    case LateAdultChapter::MyriaStation:
        return MyriaStationChapter::HandleAreaEntry(state.myria_station, state.ctx, cb, area_id);
    case LateAdultChapter::Finale:
        return FinaleChapter::HandleAreaEntry(state.finale, state.ctx, cb, area_id);
    }
    return false;
}

ChapterStatus LateAdultChapters::Step(LateAdultProgress& state, const ChapterCallbacks& cb) noexcept {
    const ChapterStatus status = StepActiveChapter(state, cb);
    if (status == ChapterStatus::Advance && state.chapter != LateAdultChapter::Finale) {
        AdvanceTo(state, NextChapter(state.chapter));
        return ChapterStatus::Running;
    }
    if (status == ChapterStatus::BadEnding) {
        state.ending = EndingOutcome::BadEnding;
        state.requested_mode = GameMode::Title;
        return ChapterStatus::BadEnding;
    }
    if (status == ChapterStatus::ReturnToTitle) {
        state.ending = EndingOutcome::GoodEnding;
        state.requested_mode = GameMode::Title;
        return ChapterStatus::ReturnToTitle;
    }
    if (status == ChapterStatus::OpenClearSave) {
        state.ending = EndingOutcome::GoodEnding;
        state.clear_save_requested = true;
        state.clear_save_flag_set = state.ctx.flags.TestEvent(kEventClearSaveFlag);
        state.requested_mode = GameMode::Field;
        return ChapterStatus::OpenClearSave;
    }
    if (state.chapter == LateAdultChapter::Finale && state.finale.stage >= FinaleStage::GoodEndingFlyover &&
        state.finale.stage < FinaleStage::Complete) {
        state.ending = EndingOutcome::GoodEnding;
        state.requested_mode = GameMode::Ending;
    }
    return status;
}

} // namespace bof3::story::late_adult
