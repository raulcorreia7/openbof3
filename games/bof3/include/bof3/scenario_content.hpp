#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace bof3 {
using namespace engine::types;

struct ScenarioTarget {
    u32 scene = 0;
    u32 step = 0;
    bool operator==(const ScenarioTarget&) const = default;
};

struct ScenarioWarp {
    u32 area = 0;
    Vec2 position{};
    u32 facing = 0;
    bool operator==(const ScenarioWarp&) const = default;
};

struct ScenarioStep {
    std::vector<u32> messages;
    std::vector<ScenarioTarget> exits;
    Opt<ScenarioWarp> warp;
    std::vector<u16> set_flags;
    Opt<u32> encounter;
    bool dynamic = false;
    bool advance_chapter = false;
};

struct ScenarioScene {
    std::vector<ScenarioStep> steps;
};

struct ScenarioChapter {
    engine::core::Str id;
    std::vector<ScenarioScene> scenes;
    std::vector<ScenarioStep> interactions;
    std::vector<std::pair<u32, ScenarioTarget>> entries;
    u32 message_count = 0, warp_count = 0, encounter_count = 0, transition_count = 0;
};

struct ScenarioEncounter {
    u32 flags, variant, slot, archive;
};

struct ScenarioCampaign {
    std::vector<ScenarioEncounter> encounters;
    std::vector<ScenarioChapter> chapters;
};

} // namespace bof3
