#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct ChapterStart {
    unsigned chapter, scene, step, timer, local_flags;
};

struct ChapterStart session_chapter_start(unsigned chapter, int advance);

#ifdef __cplusplus
}

  #include <bof3/chapter_flow.hpp>

namespace bof3::transition {
inline ChapterStart chapter_start(const ChapterFlow& flow, unsigned chapter, bool advance) {
    using Route = ChapterFlow::Route;
    const auto opening = flow.select(chapter, advance ? Route::Advance : Route::Start);
    return {opening.chapter, opening.scene, opening.step, opening.timer, opening.local_flags};
}
} // namespace bof3::transition
#endif
