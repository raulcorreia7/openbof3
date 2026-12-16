#pragma once

#include <bof3/story_bindings.hpp>

#include "session_entry.h"

namespace bof3::transition {

// The loader, hooks and script dispatcher can all yield. Only values travel back to them.
inline EntryStep dispatch_entry(const StoryBindings& controls, EntryEvent event) {
    using Entry = CampaignEntry;
    auto& entry = *controls.entry;
    switch (event) {
    case CLOSE_CAMP:
        controls.advance_entry(entry, Entry::Event::CloseCamp);
        break;
    case CLOSE_NEW_GAME:
        controls.advance_entry(entry, Entry::Event::CloseNewGame);
        break;
    case COUNT_DOWN:
        controls.advance_entry(entry, Entry::Event::Tick);
        break;
    case REQUEST_MINE:
        controls.advance_entry(entry, Entry::Event::FirstArea);
        break;
    }
    return {entry.elapsed,
            entry.remaining,
            entry.rules.mine_x,
            entry.rules.mine_y,
            entry.phase == Entry::Phase::Idle,
            entry.phase == Entry::Phase::Loading};
}

} // namespace bof3::transition
