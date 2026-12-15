#pragma once

// Typed EnTT gameplay events dispatched through SimWorld::dispatcher() so native
// systems and mod hooks can observe gameplay transitions cleanly without globals.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

namespace bof3 {
using namespace engine::types;
using engine::core::StrView;

struct AreaEnteredEvent {
    StrView area_id{};
    u32 area_index = 0u;
    u32 chapter = 0u;
    Vec2 position{};
    bool restored = false;
};

struct FieldTriggerFiredEvent {
    u32 chapter = 0u;
    u32 area_index = 0u;
    u32 scene = 0u;
    u32 sub_step = 0u;
    Vec2 position{};
};

struct ChapterChangedEvent {
    u32 previous_chapter = 0u;
    u32 next_chapter = 0u;
};

struct BattleStartedEvent {
    bool boss = false;
    bool scripted = false;
    usize party_count = 0u;
};

struct BattleEndedEvent {
    bool victory = false;
    bool defeated = false;
    bool defeat_continues = false;
    bool scripted = false;
};

struct PartyChangedEvent {
    usize active_count = 0u;
    usize reserve_count = 0u;
};

struct ModHotReloadedEvent {
    bool success = false;
    StrView status{};
};

} // namespace bof3
