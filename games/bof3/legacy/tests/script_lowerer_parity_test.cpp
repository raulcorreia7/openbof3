#include <bof3/legacy/retail_adapter.hpp>
#include <bof3/legacy/script_lowerer.hpp>
#include <content/retail/emi.hpp>
#include <engine/sim/luau_host.hpp>

#include "../../src/scenario.hpp"
#include "../src/catalog.hpp"

#include <array>
#include <atomic>
#include <cstdlib>
#include <doctest/doctest.h>
#include <format>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace bof3::legacy;

TEST_CASE("local message calls require an immediate slot in the delay instruction") {
    const std::array<u8, 24> code{
        0x89, 0x40, 0x05, 0x0c, 0x14, 0x00, 0x04, 0x24, 0x89, 0x40, 0x05, 0x0c,
        0x00, 0x00, 0x00, 0x00, 0x89, 0x40, 0x05, 0x0c, 0x02, 0x00, 0x04, 0x24,
    };
    const auto bytes = std::as_bytes(std::span{code});
    const auto lowered = lower_retail_scenario_blob("test", bytes);
    REQUIRE(lowered.ir.ops.size() == 2u);
    CHECK(lowered.ir.ops[0].kind == bof3::ScenarioOpKind::ShowDialogue);
    CHECK(lowered.ir.ops[0].arg_i32 == 20);
    CHECK(lowered.ir.ops[1].arg_i32 == 2);
    CHECK(lower_retail_scenario_blob("truncated", bytes.first(7)).ir.ops.empty());
    CHECK(engine::sim::LuauHost::validate_luau_syntax(lowered.luau_source).has_value());
}

TEST_CASE("actor conversation resolves nested conditions and rejects bad offsets") {
    const std::array<u8, 27> overlay{4,    0x2c, 0x1f, 0x80, 0xf0, 2,    28,   0xf0, 2, 4, 0xd0, 0,    0,   13,
                                     0xfd, 0xd0, 0,    0,    7,    0xfe, 0xfd, 0xd0, 0, 0, 1,    0xfe, 0xff};
    const auto bytes = std::as_bytes(std::span{overlay});
    const std::array<u16, 2> flags{0x021c, 0x0204};
    CHECK(resolve_field_message(bytes, 0, 8) == 8u);
    CHECK(resolve_field_message(bytes, 0, 0x8000) == 1u);
    CHECK(resolve_field_message(bytes, 0, 0x8000, std::span{flags}.first(1)) == 7u);
    CHECK(resolve_field_message(bytes, 0, 0x8000, flags) == 13u);
    CHECK_FALSE(resolve_field_message(bytes, 0, 0xffff));
    CHECK_FALSE(resolve_field_message(bytes, bytes.size(), 0x8000));
    CHECK_FALSE(resolve_field_message(bytes.first(12), 0, 0x8000));
}

TEST_CASE("conversation dispatch follows switch cases, default and bank selectors") {
    const std::array<u8, 24> overlay{4, 0x2c, 0x1f, 0x80, 0xf9, 0x04, 0xf4, 0x02, 0xf6, 0x05, 0xd0, 0,
                                     0, 13,   0xf8, 0xf7, 0xd0, 0,    0,    7,    0xf8, 0xf5, 0xfa, 0xff};
    const auto bytes = std::as_bytes(std::span{overlay});
    const std::array<u16, 1> flags{0x0205};
    CHECK(resolve_field_message(bytes, 0, 0x8000) == 7u);
    CHECK(resolve_field_message(bytes, 0, 0x8000, flags) == 13u);
    CHECK_FALSE(resolve_field_message(bytes.first(7), 0, 0x8000));
}

TEST_CASE("opening scenario calls and lift prompt resolve through the excavation message table") {
    const char* path = std::getenv("BOF3_DISC");
    if (!path || !*path) return;
    DiscCueReader disc;
    REQUIRE(disc.open(path).has_value());
    bof3::GameContent content{};
    load_campaign(disc, content.campaign);
    const auto& chapters = content.campaign.chapters;
    REQUIRE(chapters.size() == 20u);
    REQUIRE(content.campaign.encounters.size() == 56u);
    CHECK(content.campaign.encounters[1].slot == 4u);
    CHECK(content.campaign.encounters[1].archive == 4u);
    for (usize i = 0; i < chapters.size(); ++i) {
        CHECK(chapters[i].id == std::format("scena{:02}", i));
        CHECK_FALSE(chapters[i].scenes.empty());
        if (i < 17) CHECK_FALSE(chapters[i].entries.empty());
        for (const auto& [area_index, target] : chapters[i].entries) {
            REQUIRE(area_index < 200);
            const auto& handler = chapters[i].scenes.at(target.scene).steps.at(target.step);
            CHECK_FALSE(handler.dynamic);
            CHECK(handler.exits.size() == 1u);
        }
    }
    const auto& actor = chapters[2].interactions.at(1);
    REQUIRE(actor.exits.size() == 1u);
    CHECK(actor.exits.front().scene == 11u);
    CHECK(actor.exits.front().step == 7u);
    REQUIRE(chapters[0].scenes.size() == 12u);
    const auto& scene = chapters[0].scenes.at(2);
    REQUIRE(scene.steps.size() == 8u);
    CHECK(scene.steps[0].messages == std::vector<u32>{16});
    REQUIRE(scene.steps[4].warp);
    CHECK(scene.steps[4].warp->area == 4u);
    CHECK(scene.steps[4].warp->position == Vec2{68, 8});
    REQUIRE(chapters[0].scenes.at(5).steps.at(15).encounter == 1u);
    content.areas.resize(200);
    for (u32 id : {2u, 4u, 9u, 10u, 24u, 31u}) {
        auto& field = content.areas[id];
        field.area_id = std::format("area{:03}", id);
        const auto archive = read_archive(disc, "bin/world00/" + field.area_id + ".emi");
        field.messages = decode_field_messages(archive, &field.message_choices);
    }
    const auto& area = content.areas[2];
    REQUIRE(area.messages.size() > 32u);
    CHECK(area.messages[1].starts_with("Gary\n"));
    CHECK(area.messages[2].starts_with("Mogu\n"));
    CHECK(area.messages[32].contains("lift?"));
    const std::vector<Str> options{"Go to B1", "Go to B2", "Quit"};
    CHECK(area.message_choices[32] == options);
    engine::sim::HostBridge host;
    bof3::FieldStory story;
    bof3::ScenarioRuntime scenario;
    scenario.opening(content, 0, story);
    scenario.draw(host, 1.f);
    REQUIRE_FALSE(host.frame.labels.empty());
    CHECK(host.frame.status_banner == "Dauna Mine");
    std::vector<u32> warps;
    std::vector<Str> dialogue;
    bool battle = false;
    for (int i = 0; i < 100 && scenario.active(); ++i) {
        host.frame = {};
        scenario.draw(host, 1.f);
        if (!host.frame.status_banner.empty() && (dialogue.empty() || dialogue.back() != host.frame.status_banner))
            dialogue.push_back(host.frame.status_banner);
        scenario.update(engine::sim::HostInputConfirm);
        if (const auto warp = scenario.take_warp()) warps.push_back(warp->area);
        if (const auto id = scenario.take_encounter()) {
            CHECK(*id == 1u);
            battle = true;
            std::cout << "opening confirm ticks=" << i + 1 << " pages=" << dialogue.size() << '\n';
            break;
        }
    }
    REQUIRE(battle);
    const std::vector<u32> expected{4, 31, 2, 24, 24};
    CHECK(warps == expected);
    CHECK(std::ranges::contains(dialogue, area.messages[1]));
    CHECK(std::ranges::contains(dialogue, area.messages[2]));
    CHECK(std::ranges::contains(dialogue, content.areas[24].messages[1]));
    CHECK(story.scene == 5u);
    CHECK(story.step == 16u);
    CHECK(story.test(0x0204, 0, 1));
    scenario.victory(story);
    CHECK(story.scene == 0u);
    CHECK_FALSE(scenario.active());
    const auto executable = disc.read_file("slus_004.22");
    REQUIRE(executable);
    auto& mine = content.areas[24];
    decode_music_zones(*executable, 24, mine);
    const auto enter = [&](Vec2 position) {
        const auto* zone = mine.zone(position);
        REQUIRE(zone);
        return scenario.enter_mine(content, 0, story, mine.area_id, zone->room, position.x);
    };
    CHECK_FALSE(enter({99, 17}));
    CHECK_FALSE(scenario.enter_mine(content, 0, story, "area002", 0, 43));
    REQUIRE(enter({4, 24}));
    const auto finish_dialogue = [&]() -> Opt<u32> {
        for (int i = 0; i < 40 && scenario.active(); ++i) {
            scenario.update(engine::sim::HostInputConfirm);
            if (const auto id = scenario.take_encounter()) return id;
        }
        return {};
    };
    CHECK_FALSE(finish_dialogue());
    CHECK(story.test(0x0206, 0, 0));
    CHECK_FALSE(enter({19.99f, 20}));
    CHECK_FALSE(enter({21, 20}));
    const std::array<Vec2, 3> positions{Vec2{20.25f, 20}, Vec2{145, 27}, Vec2{166, 21}};
    for (usize i = 0; i < positions.size(); ++i) {
        REQUIRE(enter(positions[i]));
        CHECK(finish_dialogue() == 4u + i);
        scenario.victory(story);
        CHECK_FALSE(scenario.active());
        CHECK(story.scene == 0u);
        CHECK_FALSE(enter(positions[i]));
    }
    REQUIRE(scenario.enter_mine(content, 0, story, "area002", 0, 43.5f));
    REQUIRE(finish_dialogue() == 7u);
    scenario.victory(story);
    warps.clear();
    for (int i = 0; i < 40 && scenario.active() && (story.scene != 11 || story.step != 3); ++i) {
        scenario.update(engine::sim::HostInputConfirm);
        if (const auto warp = scenario.take_warp()) warps.push_back(warp->area);
    }
    CHECK(warps == std::vector<u32>{31, 1, 1, 25});
    REQUIRE(story.scene == 11);
    REQUIRE(story.step == 3);
    scenario.update(0, 2.f);
    REQUIRE(story.step == 4);
    host.frame = {};
    scenario.draw(host, 1.f);
    CHECK(host.frame.active_mode == "Cage");
    scenario.update(engine::sim::HostInputLeft);
    CHECK(story.step == 4);
    scenario.update(0);
    CHECK(story.step == 5);
    const auto tap = [&] {
        scenario.update(engine::sim::HostInputRight);
        scenario.update(0);
    };
    tap();
    for (int i = 0; i < 42; ++i) scenario.update(0);
    for (int i = 0; i < 30; ++i) tap();
    CHECK_FALSE(scenario.take_warp());
    tap();
    const auto woods = scenario.take_warp();
    REQUIRE(woods);
    CHECK(woods->area == 9);
    CHECK(woods->position == Vec2{87, 4});
    CHECK(story.scene == 1);
    CHECK(story.chapter == 1u);
    CHECK(story.scenario == 1u);
    CHECK_FALSE(story.test(0x0206, 0, 0));
    CHECK(story.test(bof3::FieldStory::local_flag(0, 6), 0, 0));
    CHECK(chapters[1].scenes.at(1).steps.at(2).messages == std::vector<u32>{2, 13, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12});
    warps.clear();
    scenario.set_hero_name("Ari");
    bool named = false;
    for (int i = 0; i < 180 && scenario.active(); ++i) {
        scenario.update(engine::sim::HostInputConfirm);
        host.frame = {};
        scenario.draw(host, 1.f);
        if (host.frame.status_banner.contains("Ari")) named = true;
        if (const auto warp = scenario.take_warp()) warps.push_back(warp->area);
    }
    CHECK(named);
    CHECK(warps == std::vector<u32>{9, 10, 10, 10, 10, 10, 10});
    CHECK(story.test(0x0200, 1, 0));
    CHECK(story.test(0x0201, 1, 0));
    CHECK(story.scene == 0u);
    CHECK_FALSE(scenario.active());
    scenario.run(content, 0, story, 25, 0, 11);
    scenario.update(0, 32.f);
    CHECK(story.step == 5);
    scenario.update(0, 30.f);
    CHECK(scenario.take_warp() == woods);
    usize previews = 0;
    for (u32 overlay = 0; overlay < chapters.size(); ++overlay) {
        for (const auto& [id, target] : chapters[overlay].entries) {
            story = {};
            scenario.run(content, 0, story, id, overlay, target.scene, target.step);
            CHECK(story.chapter == overlay);
            scenario.update(engine::sim::HostInputCancel);
            CHECK_FALSE(scenario.active());
            CHECK_FALSE(scenario.take_warp());
            ++previews;
        }
    }
    CHECK(previews == 337);
    scenario.start(content.areas[2], 32, 0);
    scenario.update(engine::sim::HostInputConfirm);
    scenario.update(engine::sim::HostInputConfirm);
    scenario.update(engine::sim::HostInputDown);
    scenario.draw(host, 1.f);
    CHECK(host.frame.active_mode == "Choice");
    CHECK(host.frame.status_banner == options[1]);
    scenario.update(engine::sim::HostInputConfirm);
    CHECK(scenario.selection() == 1u);
    CHECK(scenario.lift_destination() == "area108");
    CHECK_FALSE(scenario.active());
}

TEST_CASE("script_lowerer_parity_test: test_retail_disc_script_bulk_lowering") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || *disc_env == '\0') {
        std::cout << "[games_bof3_script_lowerer_parity] BOF3_DISC unset; skipping disc script lowering.\n";
        return;
    }

    DiscCueReader disc;
    const auto opened = disc.open(disc_env);
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));

    const auto all_emis = disc.list_files(".emi");
    std::vector<DiscFileEntry> script_emis;
    for (const auto& e : all_emis) {
        if (e.path.contains("scena") || e.path.contains("sce1") || e.path.contains("area")) {
            script_emis.push_back(e);
        }
    }
    REQUIRE_MESSAGE(script_emis.size() >= 200u, "expected >= 200 scenario/area EMI archives on retail BOF3 disc");

    engine::core::JobSystem jobs(4);
    std::atomic<usize> scripts_lowered{0};
    std::atomic<usize> luau_valid{0};
    std::atomic<usize> table_scripts{0};
    std::atomic<usize> failed{0};
    std::atomic<usize> immediate_messages{0};

    jobs.parallel_for(static_cast<u32>(script_emis.size()), 8u, [&](u32 start, u32 end, u32) {
        for (u32 idx = start; idx < end; ++idx) {
            const auto& entry = script_emis[idx];
            const auto raw = disc.read_file(entry.path);
            if (!raw) {
                failed.fetch_add(1u, std::memory_order_relaxed);
                continue;
            }
            try {
                const auto archive = content::retail::parse_emi(*raw);
                const bool is_scenario_emi = entry.path.contains("scena") || entry.path.contains("sce1");
                for (usize s = 0; s < archive.entries.size(); ++s) {
                    const auto& sub = archive.entries[s];
                    if (sub.payload.empty()) continue;

                    const Str id = entry.path + "#" + std::to_string(s);
                    const auto maybe_table = lower_retail_script_table(id, sub.payload);
                    if (maybe_table.has_value() && maybe_table->section_count > 0u) {
                        table_scripts.fetch_add(1u, std::memory_order_relaxed);
                        scripts_lowered.fetch_add(1u, std::memory_order_relaxed);
                        if (engine::sim::LuauHost::validate_luau_syntax(maybe_table->luau_source).has_value()) {
                            luau_valid.fetch_add(1u, std::memory_order_relaxed);
                        } else {
                            failed.fetch_add(1u, std::memory_order_relaxed);
                        }
                    } else if (is_scenario_emi) {
                        const auto lowered = lower_retail_scenario_blob(id, sub.payload);
                        immediate_messages.fetch_add(lowered.record_count, std::memory_order_relaxed);
                        scripts_lowered.fetch_add(1u, std::memory_order_relaxed);
                        if (engine::sim::LuauHost::validate_luau_syntax(lowered.luau_source).has_value()) {
                            luau_valid.fetch_add(1u, std::memory_order_relaxed);
                        } else {
                            failed.fetch_add(1u, std::memory_order_relaxed);
                        }
                    }
                }
            } catch (const std::exception&) {
                failed.fetch_add(1u, std::memory_order_relaxed);
            }
        }
    });

    const usize total_lowered = scripts_lowered.load(std::memory_order_relaxed);
    const usize total_valid = luau_valid.load(std::memory_order_relaxed);
    const usize total_tables = table_scripts.load(std::memory_order_relaxed);
    const usize total_failed = failed.load(std::memory_order_relaxed);

    std::cout << "[games_bof3_script_lowerer_parity] scripts_lowered=" << total_lowered << " luau_valid=" << total_valid
              << " script_tables=" << total_tables << " failed=" << total_failed << '\n';

    CHECK(immediate_messages.load() >= 193u);
    REQUIRE_MESSAGE(total_failed == 0u, "one or more retail scripts failed lowering or Luau syntax validation");
    REQUIRE_MESSAGE(total_lowered >= 25u, "expected >= 25 retail scripts lowered from BOF3_DISC");
    REQUIRE_MESSAGE(total_valid == total_lowered, "every lowered script must emit valid Luau syntax");
}

} // namespace
