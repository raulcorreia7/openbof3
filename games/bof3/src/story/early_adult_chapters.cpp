#include "early_adult_chapters.hpp"

namespace bof3::story::early_adult {

bool EarlyAdultChapters::Step(i32 chapter_id, domain::scenario::Host& host, const EarlyAdultOps& ops) noexcept {
    switch (chapter_id) {
    case kScena08Id:
        StepAdultMine(host, ops.scena08);
        return true;
    case kScena09Id:
        StepOgreRoadChapter(host, ops.scena09);
        return true;
    case kScena10Id:
        StepThievesTombChapter(host, ops.scena10);
        return true;
    case kScena11Id:
        StepShisuChapter(host, ops.scena11);
        return true;
    case kScena12Id:
        StepBlackShipChapter(host, ops.scena12);
        return true;
    case kScena13Id:
        StepOuterSeaChapter(host, ops.scena13);
        return true;
    default:
        return false;
    }
}

bool EarlyAdultChapters::StepCurrent(domain::scenario::Host& host, const EarlyAdultOps& ops) noexcept {
    if (!host.cursor) return false;
    return Step(static_cast<i32>(host.cursor->scenario_id), host, ops);
}

} // namespace bof3::story::early_adult
