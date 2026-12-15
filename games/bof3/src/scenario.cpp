#include "scenario.hpp"

#include <bof3/compat/angel_adult_factory.hpp>
#include <bof3/compat/dragnier_desert_myria.hpp>
#include <bof3/compat/manor_wyndia.hpp>
#include <bof3/compat/mine.hpp>
#include <bof3/compat/sea_voyage_ship.hpp>
#include <bof3/compat/tower_contest_rhapala.hpp>
#include <bof3/compat/woods.hpp>

#include "draw.hpp"
#include "sprite.hpp"
#include "ui_assets.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace bof3 {
namespace {
using engine::sim::HostBridge;

void append_message(ScenarioScript& script, const FieldMap& area, usize index) {
    if (index >= area.messages.size()) return;
    const auto& text = area.messages[index];
    if (!text.empty()) {
        script.ops.push_back({ScenarioOpKind::ShowDialogue, {}, 0, 0, {}, {}, {text}});
    }
    if (index < area.message_choices.size() && !area.message_choices[index].empty()) {
        script.ops.push_back({ScenarioOpKind::ShowChoice, {}, 0, 0, {}, {}, area.message_choices[index]});
    }
}

Opt<u32> parse_area_index(StrView area) {
    if (area.size() != 7 || !area.starts_with("area")) return {};
    u32 value = 0;
    for (usize i = 4; i < 7; ++i) {
        const char ch = area[i];
        if (ch < '0' || ch > '9') return {};
        value = value * 10u + static_cast<u32>(ch - '0');
    }
    return value;
}

u64 scene_flag_mask(const FieldStory& story, u32 chapter) {
    u64 mask = 0;
    for (u32 bit = 0; bit < 64; ++bit) {
        if (story.test(static_cast<u16>(0x0200u | bit), chapter, 0)) mask |= u64{1} << bit;
    }
    return mask;
}

void set_local_flag(FieldStory& story, u32 chapter, u32 bit) {
    const auto key = FieldStory::local_flag(chapter, bit & 63u);
    if (!std::ranges::contains(story.conditions, key)) story.conditions.push_back(key);
}
} // namespace

void ScenarioRuntime::message(Str text, i64 zenny) {
    stop();
    ScenarioScript script{"system", {}};
    script.ops.push_back({ScenarioOpKind::ShowDialogue, {}, 0, 0, {}, {}, {std::move(text)}});
    play(std::move(script), zenny);
}

void ScenarioRuntime::start(const FieldMap& area, usize index, i64 zenny) {
    stop();
    ScenarioScript script{area.area_id, {}};
    append_message(script, area, index);
    play(std::move(script), zenny);

    // The Dauna panels list the other floors in B1/B2/B3 order, followed by Quit.
    // The later B3 map uses slot 1 in place of the opening map's slot 32.
    if ((area.area_id == "area002" && index == 32) || (area.area_id == "area034" && index == 1))
        lift_stops_ = {"area004", "area108"};
    else if (area.area_id == "area004" && index == 32)
        lift_stops_ = {"area108", "area002"};
    else if (area.area_id == "area108" && index == 32)
        lift_stops_ = {"area004", "area002"};
}

Opt<StrView> ScenarioRuntime::lift_destination() const noexcept {
    const auto selected = selection();
    if (!selected || *selected >= lift_stops_.size() || lift_stops_[*selected].empty()) return {};
    return lift_stops_[*selected];
}

void ScenarioRuntime::stop() {
    cage_ = {};
    wood_chop_ = {};
    scheduler_.threads.clear();
    dialogue_ = {};
    choice_ = {};
    chapter_ = nullptr;
    action_ = nullptr;
    story_ = nullptr;
    content_ = nullptr;
    warp_.reset();
    pending_ = false;
    encounter_.reset();
    visited_.clear();
}

void ScenarioRuntime::opening(const GameContent& content, i64 zenny, FieldStory& story) {
    if (content.campaign.chapters.empty()) return;
    const auto& entries = content.campaign.chapters.front().entries;
    const auto first = std::ranges::find_if(entries, [](const auto& entry) { return entry.first == 4; });
    if (first != entries.end()) run(content, zenny, story, first->first, 0, first->second.scene, first->second.step);
}

bool ScenarioRuntime::enter_mine(const GameContent& content, i64 zenny, FieldStory& story, StrView area, u32 room,
                                 Opt<f32> x) {
    if (active() || story.scenario != 0 || story.chapter != 0 || story.scene != 0 || !story.test(0x0205, 0, room))
        return false;
    // SCENA00 + 0x2c80 initializes rooms. The movement callback at +0x5c18
    // compares the integer part of the player's 16.16 X coordinate.
    if (area != "area024" && area != "area002") return false;
    const bool met_miner = story.test(0x0206, 0, room);
    const auto trigger =
        x ? compat::mine_step(area == "area002" ? 2u : 24u, room, *x, met_miner, story.test(0x0207, 0, room))
          : compat::MineTrigger{};
    if (trigger.scene == 7) {
        run(content, zenny, story, 2, 0, 7);
    } else if (area == "area024" && room == 0 && !met_miner) {
        run(content, zenny, story, 24, 0, 8);
    } else if (area == "area024" && !content.campaign.chapters.empty()) {
        const auto& scenes = content.campaign.chapters.front().scenes;
        if (scenes.size() <= 6 || scenes[6].steps.empty()) return false;
        const auto& routes = scenes[6].steps.front().exits;
        if (room >= routes.size()) return false;
        if (trigger.scene == 6 || (room == 2 && !story.test(0x0208, 0, room)) ||
            (room == 4 && !story.test(0x0209, 0, room)))
            run(content, zenny, story, 24, 0, routes[room].scene, routes[room].step);
    }
    return active();
}

void ScenarioRuntime::prime_warp(const GameContent& content, i64 zenny, FieldStory& story, u32 overlay, u32 area,
                                 u32 scene, u32 step, ScenarioWarp warp) {
    stop();
    if (overlay >= content.campaign.chapters.size() || area >= content.areas.size()) return;
    content_ = &content;
    chapter_ = &content.campaign.chapters[overlay];
    story_ = &story;
    story.chapter = overlay;
    story.scenario = overlay;
    story.scene = scene;
    story.step = step;
    area_ = area;
    zenny_ = zenny;
    warp_ = warp;
}

bool ScenarioRuntime::enter_manor(const GameContent& content, i64 zenny, FieldStory& story, u32 area_num, Opt<Vec2> pos,
                                  u32 room, u32 party_size) {
    if (pos) {
        const auto trigger =
            compat::manor_step(area_num, room, party_size, 0u, pos->x, pos->y, scene_flag_mask(story, 2));
        if (trigger.set_flag) set_local_flag(story, 2, trigger.set_flag);
        if (trigger.warp_area && trigger.warp_area < content.areas.size()) {
            const ScenarioWarp dest{trigger.warp_area, {trigger.warp_x, trigger.warp_y}, trigger.warp_facing};
            prime_warp(content, zenny, story, 2, area_num, trigger.scene, trigger.sub_step, dest);
        } else if (trigger.scene) {
            run(content, zenny, story, area_num, 2, trigger.scene, trigger.sub_step);
            return true;
        }
        return active();
    }
    // SCENA02 Scene_ModeEnterArea (src/overlays/scenario/scena02/00/scene_frame.c).
    if (area_num == 0 && story.test(0x0219, 2, 0)) set_local_flag(story, 2, 3);
    if (area_num == 15 && !story.test(0x0200, 2, 0)) {
        set_local_flag(story, 2, 0);
        run(content, zenny, story, 15, 2, 2, 0);
    } else if (area_num == 11 && !story.test(0x021d, 2, 0)) {
        run(content, zenny, story, 11, 2, 19, 10);
    } else if (area_num == 3 && story.test(0x021d, 2, 0) && !story.test(0x021f, 2, 0)) {
        party_changes_.push_back(std::to_underlying(StoryPartyOp::RemoveReiTeepo));
        run(content, zenny, story, 3, 2, 21, 0);
        return true;
    } else if (area_num == 13 && room == 1 && story.test(0x021a, 2, 0) && !story.test(0x021b, 2, 0)) {
        run(content, zenny, story, 13, 2, 18, 5);
    }
    return active();
}

bool ScenarioRuntime::enter_wyndia(const GameContent& content, i64 zenny, FieldStory& story, u32 area_num,
                                   Opt<Vec2> pos, u32 room) {
    if (pos) {
        const auto flags = scene_flag_mask(story, 3);
        auto trigger = compat::wyndia_step(area_num, room, pos->x, pos->y, flags);
        if (!trigger.scene && !trigger.blocks_step) trigger = compat::wyndia_arrive(area_num, pos->x, pos->y, flags);
        if (trigger.set_flag) set_local_flag(story, 3, trigger.set_flag);
        if (trigger.message_id != 0xffffu && area_num < content.areas.size()) {
            start(content.areas[area_num], trigger.message_id, zenny);
            return active();
        }
        if (trigger.scene) {
            run(content, zenny, story, area_num, 3, trigger.scene, trigger.sub_step);
            return true;
        }
        return active();
    }
    // SCENA03 Scene_ModeEnterArea (src/overlays/scenario/scena03/00/scene_frame.c).
    if (area_num == 39 && story.test(0x0202, 3, 0) && !story.test(0x0203, 3, 0)) {
        run(content, zenny, story, 39, 3, 3, 0);
    } else if (area_num == 41 && !story.test(0x0203, 3, 0)) {
        run(content, zenny, story, 41, 3, 3, 4);
    } else if (area_num == 45 && story.test(0x0201, 3, 0) && !story.test(0x0202, 3, 0)) {
        party_changes_.push_back(std::to_underlying(StoryPartyOp::ResetToRyu));
    } else if (area_num == 69) {
        if (room == 0 && !story.test(0x0216, 3, 0)) {
            set_local_flag(story, 3, 0x16);
        } else if (room == 1 && !story.test(0x0217, 3, 0)) {
            party_changes_.push_back(std::to_underlying(StoryPartyOp::RemoveNina));
            set_local_flag(story, 3, 0x17);
        } else if (room == 0 && story.test(0x0217, 3, 0) && !story.test(0x0218, 3, 0)) {
            set_local_flag(story, 3, 0x18);
            run(content, zenny, story, 69, 3, 5, 2);
            return true;
        }
    } else if (area_num == 99 && room == 3 && !story.test(0x021b, 3, 0)) {
        set_local_flag(story, 3, 0x1b);
        run(content, zenny, story, 99, 3, 6, 6);
        return true;
    }
    return active();
}

bool ScenarioRuntime::enter_tower(const GameContent& content, i64 zenny, FieldStory& story, u32 area_num,
                                  Opt<Vec2> pos) {
    if (pos) {
        const auto trigger = compat::tower_step(area_num, 1u, pos->x, pos->y, scene_flag_mask(story, 4));
        if (trigger.set_flag) set_local_flag(story, 4, trigger.set_flag);
        if (trigger.message_id != 0xffffu && area_num < content.areas.size()) {
            start(content.areas[area_num], trigger.message_id, zenny);
            return active();
        }
        if (trigger.scene) {
            run(content, zenny, story, area_num, 4, trigger.scene, trigger.sub_step);
            return true;
        }
        return active();
    }
    return false;
}

bool ScenarioRuntime::enter_contest(const GameContent& content, i64 zenny, FieldStory& story, u32 area_num,
                                    Opt<Vec2> pos) {
    if (pos) {
        const auto trigger = compat::contest_step(area_num, pos->x, pos->y, scene_flag_mask(story, 5));
        if (trigger.scene) {
            run(content, zenny, story, area_num, 5, trigger.scene, trigger.sub_step);
            return true;
        }
        return active();
    }
    // SCENA05 Scene_ModeEnterArea: Wyndia World Map (45) advances chapter once flag 0x32 is set.
    if (area_num == 45 && story.test(0x0232, 5, 0) && !story.test(0x023e, 5, 0)) {
        set_local_flag(story, 5, 0x3e);
        chapter_advance_pending_ = true;
        return true;
    }
    if (area_num == 49 && story.test(0x0209, 5, 0) && !story.test(0x020a, 5, 0)) {
        run(content, zenny, story, 49, 5, 6, 0);
        return true;
    }
    return false;
}

bool ScenarioRuntime::enter_rhapala(const GameContent& content, i64 zenny, FieldStory& story, u32 area_num,
                                    Opt<Vec2> pos) {
    if (pos) {
        const auto trigger = compat::rhapala_step(area_num, pos->x, pos->y, scene_flag_mask(story, 6));
        if (trigger.set_flag) set_local_flag(story, 6, trigger.set_flag);
        if (trigger.scene) {
            run(content, zenny, story, area_num, 6, trigger.scene, trigger.sub_step);
            return true;
        }
        return active();
    }
    // SCENA06 Scene_ModeEnterArea: Lighthouse Outside (76) advances chapter once beacon flag 0x2c is set.
    if (area_num == 76 && story.test(0x022c, 6, 0) && !story.test(0x023f, 6, 0)) {
        set_local_flag(story, 6, 0x3f);
        chapter_advance_pending_ = true;
        return true;
    }
    if (area_num == 46 && story.test(0x020b, 6, 0) && !story.test(0x023c, 6, 0)) {
        set_local_flag(story, 6, 0x3c);
        run(content, zenny, story, 46, 6, 17, 0);
        return true;
    }
    return false;
}

bool ScenarioRuntime::enter_angel(const GameContent& content, i64 zenny, FieldStory& story, u32 area_num,
                                  Opt<Vec2> pos) {
    if (pos) {
        const auto flags = scene_flag_mask(story, 7);
        auto trigger = compat::angel_step(area_num, 1u, true, pos->x, pos->y, flags);
        if (!trigger.scene && !trigger.blocks_step) trigger = compat::gisshan_arrive(area_num, pos->x, pos->y, flags);
        if (trigger.set_flag) set_local_flag(story, 7, trigger.set_flag);
        if (trigger.message_id != 0xffffu && area_num < content.areas.size()) {
            start(content.areas[area_num], trigger.message_id, zenny);
            return active();
        }
        if (trigger.scene) {
            run(content, zenny, story, area_num, 7, trigger.scene, trigger.sub_step);
            return true;
        }
        return active();
    }
    // SCENA07 Scene_ModeEnterArea (src/overlays/scenario/scena07/00/scene_frame.c).
    if (area_num == 85 && !story.test(0x0208, 7, 0)) {
        run(content, zenny, story, 85, 7, 6, 0);
        return true;
    }
    if (area_num == 105) {
        if (!story.test(0x0200, 7, 0)) {
            run(content, zenny, story, 105, 7, 1, 0);
            return true;
        }
        if (story.test(0x0201, 7, 0) && !story.test(0x0202, 7, 0)) {
            run(content, zenny, story, 105, 7, 3, 0);
            return true;
        }
    }
    return false;
}

bool ScenarioRuntime::enter_adult(const GameContent& content, i64 zenny, FieldStory& story, u32 area_num, Opt<Vec2> pos,
                                  u32 room) {
    if (pos) {
        const auto flags = scene_flag_mask(story, 8);
        auto trigger = compat::adult_step(area_num, pos->x, pos->y, flags);
        if (!trigger.scene && !trigger.blocks_step)
            trigger = compat::adult_arrive(area_num, 1u, room, pos->x, pos->y, flags);
        if (trigger.set_flag) set_local_flag(story, 8, trigger.set_flag);
        if (trigger.scene) {
            run(content, zenny, story, area_num, 8, trigger.scene, trigger.sub_step);
            return true;
        }
        return active();
    }
    // SCENA08 Scene_ModeEnterArea (src/overlays/scenario/scena08/00/scene_frame.c).
    if (area_num == 32 && !story.test(0x0200, 8, 0)) {
        run(content, zenny, story, 32, 8, 1, 0);
        return true;
    }
    if (area_num == 12 && story.test(0x020b, 8, 0) && !story.test(0x020c, 8, 0)) {
        run(content, zenny, story, 12, 8, 8, 0);
        return true;
    }
    if (area_num == 13 && story.test(0x020e, 8, 0) && !story.test(0x020f, 8, 0)) {
        run(content, zenny, story, 13, 8, 9, 0);
        return true;
    }
    if (area_num == 154 && story.test(0x0213, 8, 0) && !story.test(0x0214, 8, 0)) {
        set_local_flag(story, 8, 0x14);
        run(content, zenny, story, 154, 8, 10, 10);
        return true;
    }
    return false;
}

bool ScenarioRuntime::enter_factory(const GameContent& content, i64 zenny, FieldStory& story, u32 area_num,
                                    Opt<Vec2> pos, u32 room) {
    if (pos) {
        const auto flags = scene_flag_mask(story, 9);
        const auto trigger = compat::factory_step(area_num, room, 1u, story.leader.value_or(0u), pos->x, pos->y, flags);
        if (trigger.set_flag) set_local_flag(story, 9, trigger.set_flag);
        if (trigger.scene) {
            run(content, zenny, story, area_num, 9, trigger.scene, trigger.sub_step);
            return true;
        }
        return active();
    }
    // SCENA09 Scene_ModeEnterArea (src/overlays/scenario/scena09/00/scene_frame.c).
    if (area_num == 69 && !story.test(0x0200, 9, 0)) {
        run(content, zenny, story, 69, 9, 1, 0);
        return true;
    }
    if (area_num == 119 && room == 2 && story.test(0x023d, 9, 0) && !story.test(0x0216, 9, 0)) {
        set_local_flag(story, 9, 0x16);
        run(content, zenny, story, 119, 9, 8, 0x1e);
        return true;
    }
    return false;
}

bool ScenarioRuntime::enter_sea(const GameContent& content, i64 zenny, FieldStory& story, u32 area_num, Opt<Vec2> pos,
                                u32 room) {
    if (pos) {
        const auto flags = scene_flag_mask(story, 10);
        auto trigger = compat::sea_step(area_num, room, 1u, true, pos->x, pos->y, flags);
        if (!trigger.scene && !trigger.blocks_step) trigger = compat::sea_arrive(area_num, room, pos->x, pos->y, flags);
        if (trigger.set_flag) set_local_flag(story, 10, trigger.set_flag);
        if (trigger.warp_area && trigger.warp_area < content.areas.size()) {
            const ScenarioWarp dest{trigger.warp_area, {trigger.warp_x, trigger.warp_y}, 0x80u};
            if (trigger.scene) {
                prime_warp(content, zenny, story, 10, area_num, trigger.scene, trigger.sub_step, dest);
                return true;
            }
            warp_ = dest;
            return true;
        }
        if (trigger.scene) {
            run(content, zenny, story, area_num, 10, trigger.scene, trigger.sub_step);
            return true;
        }
        return active();
    }
    // SCENA10 Scene_ModeEnterArea (src/overlays/scenario/scena10/00/scena10_00.c).
    if (area_num == 82 && room == 1 && story.test(0x023d, 10, 0) && !story.test(0x0204, 10, 0)) {
        run(content, zenny, story, 82, 10, 1, 0);
        return true;
    }
    return false;
}

bool ScenarioRuntime::enter_voyage(const GameContent& content, i64 zenny, FieldStory& story, u32 area_num,
                                   Opt<Vec2> pos) {
    if (pos) {
        const auto flags = scene_flag_mask(story, 11);
        const auto trigger = compat::voyage_arrive(area_num, 0u, pos->x, pos->y, flags);
        if (trigger.scene) {
            run(content, zenny, story, area_num, 11, trigger.scene, trigger.sub_step);
            return true;
        }
        return active();
    }
    // SCENA11 Scene_ModeEnterArea (src/overlays/scenario/scena11/00/scene_frame.c).
    if (area_num == 101 && story.test(0x020c, 11, 0) && !story.test(0x020e, 11, 0)) {
        run(content, zenny, story, 101, 11, 8, 0);
        return true;
    }
    return false;
}

bool ScenarioRuntime::enter_ship(const GameContent& content, i64 zenny, FieldStory& story, u32 area_num, Opt<Vec2> pos,
                                 u32 room) {
    if (pos) {
        const auto flags = scene_flag_mask(story, 12);
        auto trigger = compat::ship_step(area_num, pos->x, pos->y, 0.f, flags);
        if (!trigger.scene && !trigger.blocks_step) trigger = compat::ship_arrive(area_num, pos->x, pos->y, flags);
        if (trigger.set_flag) set_local_flag(story, 12, trigger.set_flag);
        if (trigger.scene) {
            run(content, zenny, story, area_num, 12, trigger.scene, trigger.sub_step);
            return true;
        }
        return active();
    }
    // SCENA12 Scene_ModeEnterArea (src/overlays/scenario/scena12/00/scene_frame.c).
    if (area_num == 133 && room == 2 && story.test(0x0224, 12, 0) && !story.test(0x0226, 12, 0)) {
        run(content, zenny, story, 133, 12, 5, 0x19);
        return true;
    }
    return false;
}

bool ScenarioRuntime::enter_dragnier(const GameContent& content, i64 zenny, FieldStory& story, u32 area_num,
                                     Opt<Vec2> pos, u32 room) {
    if (pos) {
        const auto flags = scene_flag_mask(story, 13);
        auto trigger =
            compat::dragnier_step(area_num, room, 0u, story.leader.value_or(0u), true, pos->x, pos->y, flags);
        if (!trigger.scene && !trigger.blocks_step)
            trigger = compat::dragnier_arrive(area_num, room, pos->x, pos->y, flags);
        if (trigger.set_flag) set_local_flag(story, 13, trigger.set_flag);
        if (trigger.scene) {
            run(content, zenny, story, area_num, 13, trigger.scene, trigger.sub_step);
            return true;
        }
        return active();
    }
    // SCENA13 Scene_ModeEnterArea (src/overlays/scenario/scena13/00/scene_frame.c).
    if (area_num == 126 && !story.test(0x0200, 13, 0)) {
        run(content, zenny, story, 126, 13, 1, 0);
        return true;
    }
    if (area_num == 144 && room == 2 && !story.test(0x0217, 13, 0)) {
        run(content, zenny, story, 144, 13, 7, 0);
        return true;
    }
    if (area_num == 145 && room == 0 && !story.test(0x0207, 13, 0)) {
        run(content, zenny, story, 145, 13, 3, 0);
        return true;
    }
    return false;
}

bool ScenarioRuntime::enter_desert(const GameContent& content, i64 zenny, FieldStory& story, u32 area_num,
                                   Opt<Vec2> pos, u32 room) {
    if (pos) {
        const auto flags = scene_flag_mask(story, 14);
        auto trigger = compat::desert_step(area_num, room, false, pos->x, pos->y, flags);
        if (!trigger.scene && !trigger.blocks_step)
            trigger = compat::desert_arrive(area_num, room, true, pos->x, pos->y, flags);
        if (trigger.set_flag) set_local_flag(story, 14, trigger.set_flag);
        if (trigger.scene) {
            run(content, zenny, story, area_num, 14, trigger.scene, trigger.sub_step);
            return true;
        }
        return active();
    }
    // SCENA14 Scene_ModeEnterArea (src/overlays/scenario/scena14/00/scene_frame.c).
    if (area_num == 142 && room == 3 && !story.test(0x021e, 14, 0)) {
        set_local_flag(story, 14, 0x1e);
        run(content, zenny, story, 142, 14, 7, 6);
        return true;
    }
    if (area_num == 191 && room == 1 && story.test(0x0205, 14, 0) && story.test(0x0208, 14, 0)) {
        set_local_flag(story, 14, 9);
        run(content, zenny, story, 191, 14, 2, 0x1e);
        return true;
    }
    return false;
}

bool ScenarioRuntime::enter_myria(const GameContent& content, i64 zenny, FieldStory& story, u32 area_num, Opt<Vec2> pos,
                                  u32 room) {
    if (pos) {
        const auto flags = scene_flag_mask(story, 15);
        auto trigger = compat::myria_step(area_num, room, false, pos->x, pos->y, flags);
        if (!trigger.scene && !trigger.blocks_step) trigger = compat::myria_arrive(area_num, pos->x, pos->y, flags);
        if (trigger.set_flag) set_local_flag(story, 15, trigger.set_flag);
        if (trigger.scene) {
            run(content, zenny, story, area_num, 15, trigger.scene, trigger.sub_step);
            return true;
        }
        return active();
    }
    return false;
}

bool ScenarioRuntime::enter_chapter(const GameContent& content, i64 zenny, FieldStory& story, StrView area,
                                    Opt<Vec2> pos, u32 room, u32 party_size) {
    if (active() || story.scene != 0 || !story.scenario || !story.chapter || story.scenario != story.chapter)
        return false;
    if (*story.scenario == 0) return enter_mine(content, zenny, story, area, room, pos ? Opt<f32>{pos->x} : Opt<f32>{});
    if (*story.scenario == 1) return enter_woods(content, zenny, story, area, pos, room);
    const auto area_num = parse_area_index(area);
    if (!area_num) return false;
    if (*story.scenario == 2) return enter_manor(content, zenny, story, *area_num, pos, room, party_size);
    if (*story.scenario == 3) return enter_wyndia(content, zenny, story, *area_num, pos, room);
    if (*story.scenario == 4) return enter_tower(content, zenny, story, *area_num, pos);
    if (*story.scenario == 5) return enter_contest(content, zenny, story, *area_num, pos);
    if (*story.scenario == 6) return enter_rhapala(content, zenny, story, *area_num, pos);
    if (*story.scenario == 7) return enter_angel(content, zenny, story, *area_num, pos);
    if (*story.scenario == 8) return enter_adult(content, zenny, story, *area_num, pos, room);
    if (*story.scenario == 9) return enter_factory(content, zenny, story, *area_num, pos, room);
    if (*story.scenario == 10) return enter_sea(content, zenny, story, *area_num, pos, room);
    if (*story.scenario == 11) return enter_voyage(content, zenny, story, *area_num, pos);
    if (*story.scenario == 12) return enter_ship(content, zenny, story, *area_num, pos, room);
    if (*story.scenario == 13) return enter_dragnier(content, zenny, story, *area_num, pos, room);
    if (*story.scenario == 14) return enter_desert(content, zenny, story, *area_num, pos, room);
    if (*story.scenario == 15) return enter_myria(content, zenny, story, *area_num, pos, room);
    return false;
}

bool ScenarioRuntime::enter_woods(const GameContent& content, i64 zenny, FieldStory& story, StrView area, Opt<Vec2> pos,
                                  u32 room) {
    if (active() || story.scenario != 1 || story.chapter != 1 || story.scene != 0) return false;
    const auto area_num = parse_area_index(area);
    if (!area_num) return false;
    if (pos) {
        const auto trigger = compat::woods_step(*area_num, pos->x, pos->y, scene_flag_mask(story, 1));
        if (trigger.set_flag) set_local_flag(story, 1, trigger.set_flag);
        if (trigger.scene) {
            run(content, zenny, story, *area_num, 1, trigger.scene, trigger.sub_step);
        } else if (trigger.warp_area && trigger.warp_area < content.areas.size()) {
            const ScenarioWarp dest{trigger.warp_area, {trigger.warp_x, trigger.warp_y}, trigger.warp_facing};
            if (*area_num == 8 && trigger.warp_area == 8 && story.test(0x0206, 1, 0) && !story.test(0x0205, 1, 0)) {
                prime_warp(content, zenny, story, 1, 8, 6, 10, dest);
            } else if (*area_num == 23 && trigger.warp_area == 23 && !story.test(0x020a, 1, 0)) {
                prime_warp(content, zenny, story, 1, 23, 8, 55, dest);
            } else if (*area_num == 22 && trigger.warp_area == 22 && trigger.sub_step == 8) {
                set_local_flag(story, 1, 13);
                prime_warp(content, zenny, story, 1, 22, 9, 8, dest);
            } else if (*area_num == 22 && trigger.warp_area == 22 && trigger.sub_step == 11) {
                prime_warp(content, zenny, story, 1, 22, 9, 11, dest);
            } else {
                warp_ = dest;
                if (trigger.sub_step) story.step = trigger.sub_step;
            }
        } else if (*area_num == 22 && trigger.sub_step == 18) {
            run(content, zenny, story, 22, 1, 9, 18);
        }
        return active();
    }
    // Scene_EnterCedarRegion (0x801f8050) dispatches mandatory area-entry scenes.
    if (*area_num == 7 && !story.test(0x0219, 1, 0)) {
        run(content, zenny, story, 7, 1, 11, 0);
    } else if (*area_num == 14 && story.test(0x021b, 1, 0) && !story.test(0x021c, 1, 0)) {
        set_local_flag(story, 1, 28);
        party_changes_.push_back(1);
    } else if (*area_num == 22 && !story.test(0x020b, 1, 0)) {
        set_local_flag(story, 1, 11);
        run(content, zenny, story, 22, 1, 9, 0);
    } else if (*area_num == 5 && !story.test(0x0215, 1, 0)) {
        run(content, zenny, story, 5, 1, 12, 0);
    } else if (*area_num == 0 && !story.test(0x023a, 1, 0)) {
        run(content, zenny, story, 0, 1, 13, 0);
    } else if (*area_num == 13 && room == 1 && story.test(0x023c, 1, 0) && !story.test(0x023e, 1, 0)) {
        run(content, zenny, story, 13, 1, 14, 0);
    }
    return active();
}

void ScenarioRuntime::run(const GameContent& content, i64 zenny, FieldStory& story, u32 area, u32 overlay, u32 scene,
                          u32 step) {
    stop();
    if (overlay >= content.campaign.chapters.size() || area >= content.areas.size()) return;
    const auto& chapter = content.campaign.chapters[overlay];
    if (scene >= chapter.scenes.size() || step >= chapter.scenes[scene].steps.size()) return;
    content_ = &content;
    chapter_ = &chapter;
    story_ = &story;
    story.chapter = overlay;
    story.scenario = overlay;
    story.scene = scene;
    story.step = step;
    area_ = area;
    zenny_ = zenny;
    advance();
}

bool ScenarioRuntime::interact(const GameContent& content, i64 zenny, FieldStory& story, u32 area, u32 action) {
    if (area >= content.areas.size()) return false;
    const auto overlay = story.chapter.value_or(content.areas[area].initial_chapter);
    if (overlay >= content.campaign.chapters.size()) return false;
    const auto& chapter = content.campaign.chapters[overlay];
    if (action >= chapter.interactions.size()) return false;
    const auto& handler = chapter.interactions[action];
    if (handler.dynamic || handler.exits.size() != 1) return false;
    stop();
    action_ = &handler;
    chapter_ = &chapter;
    content_ = &content;
    story_ = &story;
    area_ = area;
    zenny_ = zenny;
    story.scenario = overlay;
    advance();
    return active();
}

ScenarioRuntime::CustomStep ScenarioRuntime::handle_custom_step(u32 scene, u32 index) {
    // Scene_RunCageEscape pauses on the train until the player rocks the cage or timers elapse.
    if (story_->scenario == 0 && scene == 11 && (index == 3 || index == 4 || index == 5)) {
        cage_.ticks = index == 3 ? 60 : 900;
        return CustomStep::Pause;
    }
    if (story_->scenario == 2) {
        // SCENA02 Scene_RunManorApproach (scene 2) step 20 climbs into Courtyard (AREA026).
        if (scene == 2 && index == 20 && 26u < content_->areas.size()) {
            warp_ = ScenarioWarp{26u, {49.f, 75.f}, 0x8bu};
            area_ = 26u;
            story_->scene = 0;
            story_->step = 0;
            return CustomStep::Pause;
        }
        // SCENA02 Scene_RunUpperFight (scene 14) steps 6/8 branch only on leader facing; step 10 returns to field.
        if (scene == 14 && index == 6 && 27u < content_->areas.size()) {
            warp_ = ScenarioWarp{27u, {59.f, 26.f}, 0x81u};
            area_ = 27u;
            story_->step = 7;
            return CustomStep::Pause;
        }
        if (scene == 14 && index == 8 && 27u < content_->areas.size()) {
            set_local_flag(*story_, 2, 0x14);
            warp_ = ScenarioWarp{27u, {60.f, 72.f}, 0x85u};
            area_ = 27u;
            story_->step = 10;
            return CustomStep::Pause;
        }
        if (scene == 14 && index == 10) {
            story_->scene = 0;
            story_->step = 0;
            return CustomStep::Stop;
        }
        // SCENA02 Scene_ManorRoofRun (scene 16) steps 6/16/21 branch only on leader facing.
        if (scene == 16 && index == 6 && 28u < content_->areas.size()) {
            warp_ = ScenarioWarp{28u, {55.f, 9.f}, 0x81u};
            area_ = 28u;
            story_->step = 7;
            return CustomStep::Pause;
        }
        if (scene == 16 && index == 16 && 28u < content_->areas.size()) {
            set_local_flag(*story_, 2, 1);
            warp_ = ScenarioWarp{28u, {40.f, 7.f}, 0x81u};
            area_ = 28u;
            story_->step = 17;
            return CustomStep::Pause;
        }
        if (scene == 16 && index == 21 && 28u < content_->areas.size()) {
            warp_ = ScenarioWarp{28u, {39.f, 9.f}, 0x81u};
            area_ = 28u;
            story_->step = 22;
            return CustomStep::Pause;
        }
        // SCENA02 Scene_RunMcneilHeist (scene 17) step 28 also marks house heist completion flags (0x19/0x37).
        if (scene == 17 && index == 28) {
            set_local_flag(*story_, 2, 0x19);
            set_local_flag(*story_, 2, 0x37);
        }
        // SCENA02 Scene_RunBunyanRecovery (scene 21) step 7 requests chapter advance to SCENA03.
        if (scene == 21 && index == 7) {
            set_local_flag(*story_, 2, 0x20);
            chapter_advance_pending_ = true;
            story_->scene = 0;
            story_->step = 0;
            return CustomStep::Stop;
        }
        return CustomStep::None;
    }
    if (story_->scenario == 3) {
        // SCENA03 Scene_RunCastlePrison (scene 3) step 12 branches on Balio/Sunder battle outcome.
        if (scene == 3 && index == 12) {
            story_->step = battle_defeated_ ? 20u : 13u;
            battle_defeated_ = false;
            return CustomStep::Continue;
        }
        // SCENA03 Scene_WyndiaLowerRun (scene 4) step 5 & Scene_RunGenmelArrival (scene 5) step 0 release control.
        if ((scene == 4 && index == 5) || (scene == 5 && index == 0)) {
            story_->scene = 0;
            story_->step = 0;
            return CustomStep::Stop;
        }
        // SCENA03 Scene_RunBoumoreWarp (scene 8) step 20 grants Frost gene (6) and advances chapter to SCENA04.
        if (scene == 8 && index == 20) {
            set_local_flag(*story_, 3, 0x1e);
            reward_gene_ = 6u;
            chapter_advance_pending_ = true;
            story_->scene = 0;
            story_->step = 0;
            return CustomStep::Stop;
        }
        return CustomStep::None;
    }
    if (story_->scenario == 4) {
        // SCENA04 Scene_RunTowerVisit (scene 1) steps 0/27 are idle waits; Scene_RunRocketLaunch step 22 advances.
        if (scene == 1 && (index == 0 || index == 27)) {
            story_->scene = 0;
            story_->step = 0;
            return CustomStep::Stop;
        }
        if (scene == 2 && index == 14) {
            story_->step = 15;
            return CustomStep::Continue;
        }
        if (scene == 2 && index == 22) {
            set_local_flag(*story_, 4, 0x0c);
            chapter_advance_pending_ = true;
            story_->scene = 0;
            story_->step = 0;
            return CustomStep::Stop;
        }
        return CustomStep::None;
    }
    if (story_->scenario == 5) {
        // SCENA05 Scene_RunPecoBirth (scene 5): step 6 releases to Dump exploration; step 33 joins Peco.
        if (scene == 5 && index == 6) {
            story_->scene = 0;
            story_->step = 0;
            return CustomStep::Stop;
        }
        if (scene == 5 && index == 33) {
            set_local_flag(*story_, 5, 8);
            party_changes_.push_back(std::to_underlying(StoryPartyOp::JoinPeco));
            story_->step = 34;
            return CustomStep::Continue;
        }
        return CustomStep::None;
    }
    if (story_->scenario == 6) {
        // SCENA06 Scene_RunMaekyssGorge (scene 12): step 12 falls through to 13; step 17 warps back to Gorge.
        if (scene == 12 && index == 12) {
            story_->step = 13;
            return CustomStep::Continue;
        }
        if (scene == 12 && index == 17 && 67u < content_->areas.size()) {
            set_local_flag(*story_, 6, 1);
            warp_ = ScenarioWarp{67u, {29.f, 28.f}, 0x82u};
            area_ = 67u;
            story_->step = 18;
            return CustomStep::Pause;
        }
        // SCENA06 Scene_RunLighthouseBoss (scene 14): step 23 picks party bark and proceeds to step 30 (Gazer).
        if (scene == 14 && index == 23) {
            story_->step = 30;
            return CustomStep::Continue;
        }
        // SCENA06 Scene_RunBeaconLight (scene 15): step 5 lights beacon (flag 0x2c) for chapter advance.
        if (scene == 15 && index == 5) {
            set_local_flag(*story_, 6, 0x2c);
            story_->scene = 0;
            story_->step = 0;
            return CustomStep::Stop;
        }
        return CustomStep::None;
    }
    if (story_->scenario == 10) {
        // SCENA10 Scene_RunAnglerFight (scene 5) step 5 picks a party-dependent bark before step 6 (Angler).
        if (scene == 5 && index == 5) {
            story_->step = 6;
            return CustomStep::Continue;
        }
        // SCENA10 Scene_RunGaistDuel (scene 13) step 10 waits for arrive trigger (step 15).
        if (scene == 13 && index == 10) {
            story_->scene = 0;
            story_->step = 0;
            return CustomStep::Stop;
        }
        return CustomStep::None;
    }
    if (story_->scenario == 11) {
        // SCENA11 Scene_RunMarinerVoyage (scene 8) step 7 falls through into step 8.
        if (scene == 8 && index == 7) {
            story_->step = 8;
            return CustomStep::Continue;
        }
        return CustomStep::None;
    }
    if (story_->scenario == 12) {
        // SCENA12 Scene_RunAmmonite (scene 9): step 14 checks Garr bark, step 18 waits for tentacle hit count,
        // and step 24 (post-Ammonite battle wait) releases control to approach the console (step 33).
        if (scene == 9 && index == 14) {
            story_->step = 15;
            return CustomStep::Continue;
        }
        if (scene == 9 && index == 18) {
            story_->step = 20;
            return CustomStep::Continue;
        }
        if (scene == 9 && index == 24) {
            story_->scene = 0;
            story_->step = 0;
            return CustomStep::Stop;
        }
        return CustomStep::None;
    }
    if (story_->scenario == 14) {
        // SCENA14 Scene_RunTeepoFight (scene 7) step 19 waits on timer before step 20 -> Dragon Lord (step 24).
        if (scene == 7 && index == 19) {
            story_->step = 20;
            return CustomStep::Continue;
        }
        return CustomStep::None;
    }
    if (story_->scenario != 1) return CustomStep::None;

    // Scene_BunyanPlateRun (0x801f9874) step 0 branches on party leader == CHAR_ID_REI (4).
    if (scene == 5 && index == 0) {
        const bool rei_leads = story_->leader == 4;
        if (!pending_) {
            visited_.push_back({scene, index});
            ScenarioScript script{chapter_->id, {}};
            append_message(script, content_->areas[area_], rei_leads ? 8u : 7u);
            pending_ = true;
            if (!script.ops.empty()) {
                play(std::move(script), zenny_);
                return CustomStep::Pause;
            }
        }
        pending_ = false;
        story_->scene = 5;
        story_->step = rei_leads ? 2u : 1u;
        return CustomStep::Continue;
    }
    // Scene_RunBunyanRaid (0x801f9aa0): step 0 waits passively for chest 4; step 18 runs firewood trial.
    if (scene == 6 && index == 0) {
        story_->scene = 0;
        story_->step = 0;
        return CustomStep::Stop;
    }
    if (scene == 6 && index == 18) {
        wood_chop_ = {900, 0, 0, 0.f, true, false};
        return CustomStep::Pause;
    }
    // Scene_RooftopConfrontationRun (0x801fa24c): step 15 falls through to 16; step 19 releases control inside cabin.
    if (scene == 8 && index == 15) {
        story_->step = 16;
        return CustomStep::Continue;
    }
    if (scene == 8 && index == 19) {
        story_->scene = 0;
        story_->step = 0;
        return CustomStep::Stop;
    }
    // Scene_RunNueHunt (0x801fa844): passive wait states & room 1/waterfall choice branches.
    if (scene == 9 && (index == 6 || index == 9 || index == 17 || index == 26 || index == 45)) {
        story_->scene = 0;
        story_->step = 0;
        return CustomStep::Stop;
    }
    if (scene == 9 && index == 11) {
        set_local_flag(*story_, 1, 15);
        story_->scene = 0;
        story_->step = 0;
        return CustomStep::Stop;
    }
    if (scene == 9 && index == 20) {
        if (selection().value_or(0) == 0) {
            set_local_flag(*story_, 1, 16);
            story_->step = 21;
            return CustomStep::Continue;
        }
        story_->scene = 0;
        story_->step = 0;
        return CustomStep::Stop;
    }
    // Scene_RunNueExit (0x801fb218): waterfall exit choice (step 2) and post-warp branch (step 11).
    if (scene == 10 && index == 2) {
        if (selection().value_or(0) == 0) {
            story_->step = 3;
            return CustomStep::Continue;
        }
        story_->scene = 0;
        story_->step = 0;
        return CustomStep::Stop;
    }
    if (scene == 10 && index == 11) {
        if (23u >= content_->areas.size()) return CustomStep::Stop;
        const bool nue_defeated = story_->test(0x0212, 1, 0);
        const bool cubs_seen = story_->test(0x0214, 1, 0);
        warp_ = ScenarioWarp{23u, {15.f, 40.f}, 0x84u};
        area_ = 23u;
        story_->scene = 10;
        if (!nue_defeated) {
            story_->step = 12u;
        } else if (cubs_seen) {
            story_->step = 20u;
        } else {
            story_->step = 30u;
        }
        return CustomStep::Pause;
    }
    return CustomStep::None;
}

void ScenarioRuntime::on_step_commit(u32 scene, u32 index) {
    if (story_->scenario == 1) {
        // Scene_BunyanPlateRun step 12 awards ITEM_PLATE (category 0, index 34).
        if (scene == 5 && index == 12) reward_item_ = std::pair{0u, 34u};
        // Scene_RunBunyanRaid step 15 dispatches Scene_RemoveRei before the firewood trial warp.
        if (scene == 6 && index == 15) party_changes_.push_back(std::to_underlying(StoryPartyOp::RemoveRei));
        // Scene_RooftopConfrontationRun step 6 rejoins Rei (Party_JoinRei) at Mt. Glaus cabin.
        if (scene == 8 && index == 6) party_changes_.push_back(std::to_underlying(StoryPartyOp::RejoinRei));
        // Story sleeps restore HP/AP via Char_RebuildPartyStats.
        if ((scene == 8 && index == 18) || (scene == 12 && index == 10))
            party_changes_.push_back(std::to_underlying(StoryPartyOp::HealParty));
        // Scene_BeginCubsScene / Scene_RunCubsScene marks flag 20 (cubs seen).
        if (scene == 18 && index == 1) set_local_flag(*story_, 1, 20);
        return;
    }
    if (story_->scenario == 2) {
        // Scene_RunManorEntry step 6 calls Game_ScenarioDispatch(0) = Scene_RemoveRei.
        if (scene == 9 && index == 6) party_changes_.push_back(std::to_underlying(StoryPartyOp::RemoveRei));
        // Story heals via Char_RebuildPartyStats.
        if ((scene == 2 && index == 30) || (scene == 17 && index == 29) || (scene == 21 && index == 1))
            party_changes_.push_back(std::to_underlying(StoryPartyOp::HealParty));
        // Scene_GrantManorZenny awards +50 Zenny.
        if (scene == 23 && index == 0) reward_zenny_ = 50;
        // Scene_RunGuardBribe spends 50 Zenny on bribe acceptance.
        if (scene == 24 && (index == 1 || index == 11 || index == 21)) reward_zenny_ = -50;
        return;
    }
    if (story_->scenario == 3) {
        // Scene_RunMyrnegAwakening step 4 discovers Flame gene (index 0).
        if (scene == 1 && index == 4) reward_gene_ = 0u;
        // Scene_RunCastlePrison steps 7/22 and Scene_RunBoumoreClimb step 9 restore HP/AP.
        if ((scene == 3 && (index == 7 || index == 22)) || (scene == 6 && index == 9))
            party_changes_.push_back(std::to_underlying(StoryPartyOp::HealParty));
        // Scene_RunGenmelArrival step 11 calls Scene_RunScenario(1) = Party_JoinNinaYoung.
        if (scene == 5 && index == 11) party_changes_.push_back(std::to_underlying(StoryPartyOp::JoinNina));
        return;
    }
    if (story_->scenario == 4) {
        if (scene == 1 && index == 1) party_changes_.push_back(std::to_underlying(StoryPartyOp::PartyRyuNinaMomo));
        if (scene == 1 && index == 14) party_changes_.push_back(std::to_underlying(StoryPartyOp::HealParty));
        return;
    }
    if (story_->scenario == 5) {
        if (scene == 8 && index == 1) party_changes_.push_back(std::to_underlying(StoryPartyOp::HealParty));
        if (scene == 18 && index == 0) party_changes_.push_back(std::to_underlying(StoryPartyOp::JoinGarr));
        return;
    }
    if (story_->scenario == 6) {
        if ((scene == 3 || scene == 5 || scene == 7 || scene == 8 || scene == 9) && index == 0)
            party_changes_.push_back(std::to_underlying(StoryPartyOp::HealParty));
        return;
    }
    if (story_->scenario == 7) {
        if (scene == 6 && index == 11) party_changes_.push_back(std::to_underlying(StoryPartyOp::ResetToRyu));
        return;
    }
    if (story_->scenario == 8) {
        if (scene == 11 && index == 3) party_changes_.push_back(std::to_underlying(StoryPartyOp::PartyRyuNinaRei));
        return;
    }
    if (story_->scenario == 9) {
        if (scene == 1 && index == 1) party_changes_.push_back(std::to_underlying(StoryPartyOp::JoinGarr));
        return;
    }
}

void ScenarioRuntime::advance() {
    while (chapter_ && story_ && !warp_ && !encounter_ && !dialogue_.active && !choice_.active) {
        const auto scene = story_->scene;
        const auto index = story_->step;
        if (!action_ && (scene >= chapter_->scenes.size() || index >= chapter_->scenes[scene].steps.size())) break;
        if (!action_) {
            const auto custom = handle_custom_step(scene, index);
            if (custom == CustomStep::Continue) continue;
            if (custom == CustomStep::Pause) return;
            if (custom == CustomStep::Stop) break;
        }
        const auto& step = action_ ? *action_ : chapter_->scenes[scene].steps[index];
        if (step.dynamic || step.exits.size() != 1) break;
        if (!pending_) {
            const ScenarioTarget target{scene, index};
            if (std::ranges::contains(visited_, target)) break;
            if (!action_) visited_.push_back(target);
            ScenarioScript script{chapter_->id, {}};
            for (const auto slot : step.messages) append_message(script, content_->areas[area_], slot);
            pending_ = true;
            if (!script.ops.empty()) {
                play(std::move(script), zenny_);
                return;
            }
        }
        pending_ = false;
        const bool was_action = action_ != nullptr;
        action_ = nullptr;
        for (u16 flag : step.set_flags) {
            const auto key = (flag >> 8) == 2 ? FieldStory::local_flag(story_->scenario.value(), flag & 63u) : flag;
            if (!std::ranges::contains(story_->conditions, key)) story_->conditions.push_back(key);
        }
        if (!was_action) on_step_commit(scene, index);
        if (step.advance_chapter && !step.warp) chapter_advance_pending_ = true;
        story_->scene = step.exits.front().scene;
        story_->step = step.exits.front().step;
        if (step.warp) {
            if (step.warp->area >= content_->areas.size()) break;
            warp_ = step.warp;
            area_ = step.warp->area;
            // SCENA00 + 0x29b0 distinguishes the outbound mine cart from the
            // opening ride via local flag 1. Its return warp clears the scene.
            if (story_->scenario == 0 && area_ == 31 && story_->scene == 0 && story_->test(0x0201, 0, 0))
                story_->scene = 9;
            // The Cedar Woods arrival resets the scene on leaving the
            // forest. The house entry routine starts Scene_RunWakingCabin.
            if (story_->scenario == 1 && scene == 1 && area_ == 10 && story_->scene == 0 && !story_->test(0x0201, 1, 0))
                story_->scene = 2;
            return;
        }
        if (step.encounter) {
            encounter_ = step.encounter;
            return;
        }
    }
    if (!dialogue_.active && !choice_.active && !warp_ && !encounter_) stop();
}

Opt<ScenarioWarp> ScenarioRuntime::take_warp() {
    const auto warp = std::exchange(warp_, {});
    if (warp && story_ && story_->scenario == 1 && warp->area == 14 && story_->test(0x021b, 1, 0) &&
        !story_->test(0x021c, 1, 0)) {
        party_changes_.push_back(1);
    }
    // A checkpoint preview may be cancelled before the field load. Commit
    // Scene_RequestChapterAdvance only when the host accepts the warp.
    if (!warp || !chapter_ || visited_.empty()) return warp;
    const auto origin = visited_.back();
    const auto& step = chapter_->scenes[origin.scene].steps[origin.step];
    if (!step.advance_chapter && !chapter_advance_pending_) {
        if (story_ && story_->scene == 0 && !dialogue_.active && !choice_.active && !encounter_) stop();
        return warp;
    }
    chapter_advance_pending_ = false;
    // GAME + 0xa514 increments the overlay and skips the alternate intro.
    const u32 next = *story_->scenario == 15 ? 17 : *story_->scenario + 1;
    if (next >= content_->campaign.chapters.size()) return warp;
    story_->chapter = next;
    story_->scenario = next;
    story_->scene = story_->step = 0;
    chapter_ = &content_->campaign.chapters[next];
    visited_.clear();
    // SCENA01 + 0x17c0 selects the first Cedar Woods scene on a fresh chapter.
    if (next == 1 && area_ == 9 && !story_->test(0x0200, 1, 0))
        story_->scene = 1;
    else
        stop();
    return warp;
}

bool ScenarioRuntime::commit_pending_chapter_advance(const GameContent& content, FieldStory& story) {
    if (!chapter_advance_pending_ || !story.scenario) return false;
    const u32 next = *story.scenario == 15 ? 17 : *story.scenario + 1;
    chapter_advance_pending_ = false;
    if (next >= content.campaign.chapters.size()) return false;
    story.chapter = next;
    story.scenario = next;
    story.scene = 0;
    story.step = 0;
    stop();
    return true;
}

Opt<u32> ScenarioRuntime::take_encounter() {
    return std::exchange(encounter_, {});
}

Opt<u32> ScenarioRuntime::take_party_change() {
    if (party_changes_.empty()) return {};
    const u32 next = party_changes_.front();
    party_changes_.erase(party_changes_.begin());
    return next;
}

Opt<std::pair<u32, u32>> ScenarioRuntime::take_reward_item() {
    return std::exchange(reward_item_, {});
}

Opt<i64> ScenarioRuntime::take_reward_zenny() {
    return std::exchange(reward_zenny_, {});
}

Opt<u32> ScenarioRuntime::take_reward_gene() {
    return std::exchange(reward_gene_, {});
}

bool ScenarioRuntime::defeat_continues() const noexcept {
    if (!story_ || !story_->scenario) return false;
    // SCENA02 Scene_RunCabinAttack (Balio/Sunder capture) and SCENA03 Scene_RunCastlePrison (Balio/Sunder rescue).
    if (*story_->scenario == 2 && story_->scene == 19) return true;
    if (*story_->scenario == 3 && story_->scene == 3) return true;
    if (*story_->scenario == 5 && story_->scene == 18) return true;
    if (*story_->scenario == 6 && story_->scene == 8) return true;
    if (*story_->scenario == 7 && story_->scene == 6) return true;
    return false;
}

void ScenarioRuntime::victory(FieldStory& story) {
    // Retail Battle_End increments g_ScenarioState.sub_step past empty battle-wait states.
    if (&story != story_) return;
    battle_defeated_ = false;
    if (chapter_ && story.scene < chapter_->scenes.size()) {
        const auto& steps = chapter_->scenes[story.scene].steps;
        if (story.step < steps.size() && !steps[story.step].dynamic && steps[story.step].exits.empty() &&
            story.step + 1u < steps.size()) {
            ++story.step;
        }
    }
    advance();
}

void ScenarioRuntime::defeat(FieldStory& story) {
    if (&story != story_) return;
    battle_defeated_ = true;
    if (chapter_ && story.scene < chapter_->scenes.size()) {
        const auto& steps = chapter_->scenes[story.scene].steps;
        if (story.step < steps.size() && !steps[story.step].dynamic && steps[story.step].exits.empty() &&
            story.step + 1u < steps.size()) {
            ++story.step;
        }
    }
    advance();
}

void ScenarioRuntime::play(ScenarioScript script, i64 zenny) {
    scheduler_.threads.clear();
    dialogue_ = {};
    choice_ = {};
    lift_stops_ = {};
    zenny_ = zenny;
    scheduler_.start(std::move(script));
    resume();
}

void ScenarioRuntime::resume() {
    ScenarioContext context;
    context.dialogue = &dialogue_;
    context.choice = &choice_;
    context.zenny = zenny_;
    context.hero_name = hero_name_;
    scheduler_.step(context);
    if (dialogue_.active) dialogue_.step_typewriter(1);
}

void ScenarioRuntime::rock_cage(u32 keys, f32 dt) {
    using namespace engine::sim;
    // Keep an edge that lands between the original 30 Hz field updates.
    cage_.pressed |= (keys & (HostInputLeft | HostInputRight | HostInputUp | HostInputDown)) != 0;
    cage_.fraction += std::clamp(dt, 0.f, 60.f) * 30.f;
    while (cage_.fraction >= 1.f) {
        cage_.fraction -= 1.f;
        const bool pressed = std::exchange(cage_.pressed, false);
        --cage_.ticks;
        if (story_->step == 3) {
            if (!cage_.ticks) {
                story_->step = 4;
                cage_.ticks = 900;
            }
            continue;
        }
        if (story_->step == 4) {
            if (pressed || !cage_.ticks) {
                story_->step = 5;
                cage_.ticks = 900;
            }
            continue;
        }
        if (pressed) {
            ++cage_.presses;
            cage_.idle = 0;
        } else if (++cage_.idle >= 21) {
            cage_.presses = 0;
            cage_.idle = 0;
        }
        if (cage_.presses >= 31 || !cage_.ticks) {
            cage_ = {};
            story_->step = 6;
            advance();
            return;
        }
    }
}

void ScenarioRuntime::step_wood_chop(u32 keys, f32 dt) {
    using namespace engine::sim;
    wood_chop_.pressed |= (keys & (HostInputAction | HostInputConfirm)) != 0;
    wood_chop_.fraction += std::clamp(dt, 0.f, 60.f) * 30.f;
    while (wood_chop_.fraction >= 1.f && wood_chop_.ticks > 0) {
        wood_chop_.fraction -= 1.f;
        const bool pressed = std::exchange(wood_chop_.pressed, false);
        if (pressed && wood_chop_.ready) {
            ++wood_chop_.logs;
            wood_chop_.ready = false;
            wood_chop_.cooldown = 10;
        } else if (!wood_chop_.ready) {
            if (wood_chop_.cooldown > 0) --wood_chop_.cooldown;
            if (wood_chop_.cooldown == 0) wood_chop_.ready = true;
        }
        --wood_chop_.ticks;
        if (wood_chop_.ticks == 0) {
            const bool passed = wood_chop_.logs >= 16;
            wood_chop_ = {};
            if (passed) {
                story_->step = 25;
            } else {
                std::erase_if(visited_,
                              [](const ScenarioTarget& t) { return t.scene == 6 && (t.step == 18 || t.step == 21); });
                story_->step = 21;
            }
            advance();
            return;
        }
    }
}

void ScenarioRuntime::update(u32 keys, f32 dt) {
    using namespace engine::sim;
    // Mine events can consume their one-shot flags before the dialogue.
    // Keep that continuation alive while allowing checkpoint previews to close.
    const bool escaping = story_ && story_->scenario == 0 && story_->scene >= 6 && story_->test(0x0205, 0, 0);
    const bool wood_trial = wood_chop_.ticks && story_ && story_->test(0x0205, 1, 0);
    if ((keys & HostInputCancel) && !escaping && !wood_trial) {
        stop();
        return;
    }
    if (story_ && cage_.ticks) {
        rock_cage(keys, dt);
        return;
    }
    if (story_ && wood_chop_.ticks) {
        step_wood_chop(keys, dt);
        return;
    }
    if (choice_.active) {
        if (keys & HostInputDown) choice_.move_cursor(1);
        if (keys & HostInputUp) choice_.move_cursor(-1);
        if (keys & HostInputConfirm) {
            (void)choice_.commit();
            resume();
            if (chapter_) advance();
        }
        return;
    }
    if (!dialogue_.active) {
        if (chapter_) advance();
        return;
    }
    const bool confirm = (keys & HostInputConfirm) != 0;
    if (confirm && dialogue_.waiting_confirm) {
        if (!dialogue_.advance_page()) {
            resume();
            if (chapter_) advance();
        } else {
            dialogue_.step_typewriter(1);
        }
        return;
    }
    dialogue_.step_typewriter(confirm ? dialogue_.current_page_text().size() : 1);
}

void ScenarioRuntime::draw(HostBridge& host, f32 scale) const {
    if (!dialogue_.active && !choice_.active && (!cage_.ticks || !story_ || story_->step == 3) &&
        (!wood_chop_.ticks || !story_))
        return;
    auto& frame = host.frame;
    const f32 aspect = static_cast<f32>(host.width) / static_cast<f32>(host.height);
    const f32 width = std::min(.89f, 1.14f / aspect);
    const f32 x = (1.f - width) * .5f;
    const f32 left = x + .088f * width;
    const f32 size = .041f * scale;
    const Vec4 gold{1.f, .84f, .52f, 1.f};
    frame.active_mode = choice_.active ? "Choice" : "Dialogue";
    frame.reload_safe = false;
    frame.status_banner = dialogue_.current_page_text();
    draw_window(host, x, .62f, width, .32f);
    if (story_ && wood_chop_.ticks) {
        const u32 secs = wood_chop_.ticks / 30u;
        const u32 hundredths = ((wood_chop_.ticks % 30u) * 100u) / 30u;
        frame.active_mode = "WoodChop";
        frame.status_banner =
            std::format("Chop firewood: {}/16 logs ({:02}.{:02}s)", wood_chop_.logs, secs, hundredths);
        frame.counters.emplace_back("wood_logs", wood_chop_.logs);
        frame.counters.emplace_back("wood_ticks", wood_chop_.ticks);
        frame.counters.emplace_back("wood_ready", wood_chop_.ready ? 1u : 0u);
        label(frame, left, .676f, size, frame.status_banner, gold);
        label(frame, left, .742f, size,
              wood_chop_.ready ? "Log set! Press Action or Confirm to chop" : "Setting log...");
        const f32 length = width * .824f;
        const f32 progress = std::min(1.f, static_cast<f32>(wood_chop_.logs) / 16.f);
        rect(frame, left, .826f, length, .022f, Vec4{.09f, .09f, .17f, 1.f}, 15);
        rect(frame, left, .826f, length * progress, .022f, gold, 16);
        return;
    }
    if (story_ && cage_.ticks) {
        constexpr float base = .55f;
        const float height = .24f * scale;
        draw_car(host, .5f, base + height * .25f, height * 1.03f, 5);
        float sway = 0;
        if (cage_.presses) sway = cage_.presses % 2 == 0 ? .035f : -.035f;
        const float center = .5f + sway * height / aspect;
        if (frame.sprites.size() > whelp_pose && frame.sprites[whelp_pose].height) {
            draw_sprite(frame, frame.sprites[whelp_pose], {center, base - height * .18f}, height * .48f, aspect, true,
                        6);
        }
        draw_cage(host, center, base, height, 7);
        frame.active_mode = "Cage";
        frame.status_banner = "Tap directions to rock the cage";
        frame.counters.emplace_back("cage_presses", cage_.presses);
        frame.counters.emplace_back("cage_ticks", cage_.ticks);
        label(frame, left, .704f, size, frame.status_banner);
        const f32 length = width * .824f;
        rect(frame, left, .806f, length, .02f, Vec4{.09f, .09f, .17f, 1.f}, 15);
        rect(frame, left, .806f, length * static_cast<f32>(cage_.presses) / 31.f, .02f, gold, 16);
        return;
    }
    if (choice_.active) {
        const usize end = std::min(choice_.options.size(), choice_.scroll_offset + choice_.visible_rows);
        for (usize i = choice_.scroll_offset; i < end; ++i) {
            const f32 y = .671f + static_cast<f32>(i - choice_.scroll_offset) * .054f;
            if (i == choice_.cursor) draw_cursor(host, left - .054f * width, y, size);
            label(frame, left, y, size, choice_.options[i], i == choice_.cursor ? gold : Vec4{1});
        }
        frame.status_banner = choice_.options[choice_.cursor];
        frame.counters.emplace_back("options", choice_.options.size());
        return;
    }

    auto text = dialogue_.current_page_text().substr(0, dialogue_.revealed_chars);
    f32 y = .664f;
    while (!text.empty()) {
        const auto end = text.find('\n');
        label(frame, left, y, size, text.substr(0, end));
        if (end == StrView::npos) break;
        text.remove_prefix(end + 1);
        y += .05f;
    }
    if (dialogue_.waiting_confirm) draw_cursor(host, x + width * .89f, .85f, .034f * scale);
}
} // namespace bof3
