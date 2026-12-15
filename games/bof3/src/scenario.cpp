#include "scenario.hpp"

#include <bof3/compat/mine.hpp>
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

void ScenarioRuntime::prime_warp(const GameContent& content, i64 zenny, FieldStory& story, u32 area, u32 scene,
                                 u32 step, ScenarioWarp warp) {
    stop();
    if (content.campaign.chapters.size() <= 1 || area >= content.areas.size()) return;
    content_ = &content;
    chapter_ = &content.campaign.chapters[1];
    story_ = &story;
    story.chapter = 1;
    story.scenario = 1;
    story.scene = scene;
    story.step = step;
    area_ = area;
    zenny_ = zenny;
    warp_ = warp;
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
                prime_warp(content, zenny, story, 8, 6, 10, dest);
            } else if (*area_num == 23 && trigger.warp_area == 23 && !story.test(0x020a, 1, 0)) {
                prime_warp(content, zenny, story, 23, 8, 55, dest);
            } else if (*area_num == 22 && trigger.warp_area == 22 && trigger.sub_step == 8) {
                set_local_flag(story, 1, 13);
                prime_warp(content, zenny, story, 22, 9, 8, dest);
            } else if (*area_num == 22 && trigger.warp_area == 22 && trigger.sub_step == 11) {
                prime_warp(content, zenny, story, 22, 9, 11, dest);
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
        party_change_ = 1;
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
    if (story_->scenario != 1) return;
    // Scene_BunyanPlateRun step 12 awards ITEM_PLATE (category 0, index 34).
    if (scene == 5 && index == 12) reward_item_ = std::pair{0u, 34u};
    // Scene_RunBunyanRaid step 15 dispatches Scene_RemoveRei before the firewood trial warp.
    if (scene == 6 && index == 15) party_change_ = 2;
    // Scene_RooftopConfrontationRun step 6 rejoins Rei (Party_JoinRei) at Mt. Glaus cabin.
    if (scene == 8 && index == 6) party_change_ = 3;
    // Story sleeps restore HP/AP via Char_RebuildPartyStats.
    if ((scene == 8 && index == 18) || (scene == 12 && index == 10)) party_change_ = 4;
    // Scene_BeginCubsScene / Scene_RunCubsScene marks flag 20 (cubs seen).
    if (scene == 18 && index == 1) set_local_flag(*story_, 1, 20);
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
        party_change_ = 1;
    }
    // A checkpoint preview may be cancelled before the field load. Commit
    // Scene_RequestChapterAdvance only when the host accepts the warp.
    if (!warp || !chapter_ || visited_.empty()) return warp;
    const auto origin = visited_.back();
    const auto& step = chapter_->scenes[origin.scene].steps[origin.step];
    if (!step.advance_chapter) {
        if (story_ && story_->scene == 0 && !dialogue_.active && !choice_.active && !encounter_) stop();
        return warp;
    }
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

Opt<u32> ScenarioRuntime::take_encounter() {
    return std::exchange(encounter_, {});
}

Opt<u32> ScenarioRuntime::take_party_change() {
    return std::exchange(party_change_, {});
}

Opt<std::pair<u32, u32>> ScenarioRuntime::take_reward_item() {
    return std::exchange(reward_item_, {});
}

void ScenarioRuntime::victory(FieldStory& story) {
    // The mine battles return to their completion handlers after the wait state.
    if (&story != story_) return;
    if (story.scenario == 0 && ((story.scene == 5 && story.step == 16) ||
                                (story.scene == 6 && (story.step == 12 || story.step == 22 || story.step == 32)) ||
                                (story.scene == 7 && story.step == 2)))
        ++story.step;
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
