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
    CHECK(previews == 339);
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

TEST_CASE("SCENA02 through SCENA19 campaign progression, party ops, genes, battles, and chapter advance") {
    const char* path = std::getenv("BOF3_DISC");
    if (!path || !*path) return;
    DiscCueReader disc;
    REQUIRE(disc.open(path).has_value());
    bof3::GameContent content{};
    load_campaign(disc, content.campaign);
    content.areas.resize(200);
    for (const auto& entry : disc.list_files()) {
        if (!entry.path.starts_with("bin/world") || !entry.path.ends_with(".emi")) continue;
        const auto pos = entry.path.rfind("area");
        if (pos == Str::npos || pos + 7 > entry.path.size()) continue;
        const u32 id = static_cast<u32>(std::stoul(entry.path.substr(pos + 4, 3)));
        if (id >= content.areas.size()) continue;
        auto& field = content.areas[id];
        field.area_id = std::format("area{:03}", id);
        if (id == 0u || id == 3u || id == 5u || id == 11u || id == 13u || id == 15u || id == 26u || id == 27u ||
            id == 28u || id == 37u || id == 39u || id == 41u || id == 45u || id == 50u || id == 51u || id == 69u ||
            id == 71u || id == 99u) {
            const auto archive = read_archive(disc, entry.path);
            field.messages = decode_field_messages(archive, &field.message_choices);
        }
    }

    struct Trace {
        std::vector<u32> warps;
        std::vector<u32> battles;
        std::vector<u32> party_ops;
        std::vector<u32> genes;
        i64 zenny_delta = 0;
        bool advanced = false;
    };
    const auto drain = [&](bof3::ScenarioRuntime& sc, bof3::FieldStory& story, bool lose_battle = false) {
        Trace out;
        for (int tick = 0; tick < 512 && sc.active(); ++tick) {
            while (const auto op = sc.take_party_change()) out.party_ops.push_back(*op);
            if (const auto g = sc.take_reward_gene()) out.genes.push_back(*g);
            if (const auto z = sc.take_reward_zenny()) out.zenny_delta += *z;
            if (const auto w = sc.take_warp()) {
                out.warps.push_back(w->area);
                continue;
            }
            if (const auto enc = sc.take_encounter()) {
                out.battles.push_back(*enc);
                if (lose_battle && sc.defeat_continues())
                    sc.defeat(story);
                else
                    sc.victory(story);
                continue;
            }
            sc.update(engine::sim::HostInputConfirm);
        }
        while (const auto op = sc.take_party_change()) out.party_ops.push_back(*op);
        if (const auto g = sc.take_reward_gene()) out.genes.push_back(*g);
        if (const auto z = sc.take_reward_zenny()) out.zenny_delta += *z;
        out.advanced = sc.commit_pending_chapter_advance(content, story);
        return out;
    };

    // SCENA02: Manor approach, Rocky gate, Manor entry (RemoveRei), fights, Amalgam heist, Cabin Attack, Bunyan ->
    // SCENA03.
    bof3::FieldStory story;
    story.chapter = 2;
    story.scenario = 2;
    bof3::ScenarioRuntime sc;

    REQUIRE(sc.enter_chapter(content, 100, story, "area015"));
    auto t = drain(sc, story);
    CHECK(story.test(0x0200, 2, 0));
    CHECK(story.test(0x0204, 2, 0));
    CHECK(std::ranges::contains(t.warps, 15u));

    // Rocky courtyard gate fight (Scene 8)
    story.conditions.push_back(bof3::FieldStory::local_flag(2, 0x32));
    REQUIRE(sc.enter_chapter(content, 100, story, "area026", Vec2{52.f, 8.f}, 0, 3));
    t = drain(sc, story);
    CHECK_FALSE(t.battles.empty());
    CHECK(story.test(0x0207, 2, 0));

    // Manor entry removes Rei and warps to AREA027
    REQUIRE(sc.enter_chapter(content, 100, story, "area026", Vec2{30.f, 50.f}, 0, 3));
    t = drain(sc, story);
    CHECK(std::ranges::contains(t.party_ops, std::to_underlying(bof3::StoryPartyOp::RemoveRei)));
    CHECK(std::ranges::contains(t.warps, 27u));

    // Manor gallery & upper fights (Scenes 12, 13, 14)
    for (const auto& [pt, flag_bit] :
         std::array<std::pair<Vec2, u32>, 3>{{{{9.f, 64.f}, 0x11u}, {{13.5f, 3.f}, 0x13u}, {{57.f, 72.f}, 0x14u}}}) {
        REQUIRE(sc.enter_chapter(content, 100, story, "area027", pt, 0, 2));
        t = drain(sc, story);
        CHECK_FALSE(t.battles.empty());
        CHECK(story.test(static_cast<u16>(0x0200u | flag_bit), 2, 0));
    }

    // Roof Amalgam heist (Scene 17) warps through McNeil (0) -> House (5) and sets 0x19/0x36/0x37.
    REQUIRE(sc.enter_chapter(content, 100, story, "area028", Vec2{35.f, 95.f}, 0, 2));
    t = drain(sc, story);
    CHECK_FALSE(t.battles.empty());
    CHECK(std::ranges::contains(t.warps, 0u));
    CHECK(std::ranges::contains(t.warps, 5u));
    CHECK(story.test(0x0219, 2, 0));
    CHECK(story.test(0x0236, 2, 0));

    // Cabin Attack (Scene 19): Balio & Sunder capture battle continues even on defeat and warps to Bunyan (3).
    REQUIRE(sc.enter_chapter(content, 100, story, "area011"));
    t = drain(sc, story, /*lose_battle=*/true);
    CHECK_FALSE(t.battles.empty());
    CHECK(story.test(0x021d, 2, 0));
    CHECK(story.test(0x021e, 2, 0));
    CHECK(std::ranges::contains(t.warps, 3u));

    // Bunyan recovery (Scene 21): removes Rei/Teepo, heals Ryu, sets 0x1f; exiting sets 0x20 and advances to SCENA03!
    REQUIRE(sc.enter_chapter(content, 100, story, "area003"));
    t = drain(sc, story);
    CHECK(std::ranges::contains(t.party_ops, std::to_underlying(bof3::StoryPartyOp::RemoveReiTeepo)));
    CHECK(story.test(0x021f, 2, 0));
    REQUIRE(sc.enter_chapter(content, 100, story, "area003", Vec2{85.5f, 28.f}, 0, 1));
    t = drain(sc, story);
    CHECK(story.test(bof3::FieldStory::local_flag(2, 0x20), 2, 0));
    CHECK(t.advanced);
    CHECK(story.chapter == 3u);
    CHECK(story.scenario == 3u);

    // SCENA03: Mt. Myrneg awakening (Flame gene 0) chains through Wyndia World Map (45) -> Castle (39) -> Basement
    // (41)!
    story.conditions.push_back(bof3::FieldStory::local_flag(3, 0));
    REQUIRE(sc.enter_chapter(content, 100, story, "area051", Vec2{3.f, 4.f}, 0, 1));
    t = drain(sc, story);
    CHECK(std::ranges::contains(t.genes, 0u));
    CHECK(std::ranges::contains(t.warps, 45u));
    CHECK(std::ranges::contains(t.warps, 39u));
    CHECK(std::ranges::contains(t.warps, 41u));
    CHECK(story.test(0x0202, 3, 0));
    CHECK(story.test(0x0203, 3, 0));
    CHECK(story.test(0x0206, 3, 0));

    // Basement trigger (92, 7) -> Balio & Sunder rescue battle (defeat path heals via Char_RebuildPartyStats)
    REQUIRE(sc.enter_chapter(content, 100, story, "area041", Vec2{92.f, 7.f}, 0, 1));
    t = drain(sc, story, /*lose_battle=*/true);
    CHECK_FALSE(t.battles.empty());
    CHECK(story.test(0x0207, 3, 0));
    CHECK(std::ranges::contains(t.party_ops, std::to_underlying(bof3::StoryPartyOp::HealParty)));

    // Eygnock Road -> Genmel arrival rejoins Nina and warps to AREA050
    story.conditions.push_back(bof3::FieldStory::local_flag(3, 0x16));
    story.conditions.push_back(bof3::FieldStory::local_flag(3, 0x17));
    REQUIRE(sc.enter_chapter(content, 100, story, "area069", {}, 0, 1));
    t = drain(sc, story);
    CHECK(std::ranges::contains(t.party_ops, std::to_underlying(bof3::StoryPartyOp::JoinNina)));
    CHECK(std::ranges::contains(t.warps, 50u));
    CHECK(story.test(0x021a, 3, 0));

    // Mt. Boumore 2nd arrive trigger (15, 73) -> Scene_RunBoumoreWarp grants Frost gene 6 and advances to SCENA04!
    REQUIRE(sc.enter_chapter(content, 100, story, "area071", Vec2{15.f, 73.f}, 0, 2));
    t = drain(sc, story);
    CHECK(std::ranges::contains(t.genes, 6u));
    CHECK(story.test(bof3::FieldStory::local_flag(3, 0x1e), 3, 0));
    CHECK(t.advanced);
    CHECK(story.chapter == 4u);
    CHECK(story.scenario == 4u);

    // SCENA04: Momo's Tower step (AREA040) -> Momo joins; Rocket Launch (Scene 2) -> SCENA05!
    REQUIRE(sc.enter_chapter(content, 100, story, "area040", Vec2{88.f, 20.f}, 0, 2));
    t = drain(sc, story);
    CHECK(story.test(0x0202, 4, 0));
    CHECK(std::ranges::contains(t.party_ops, std::to_underlying(bof3::StoryPartyOp::PartyRyuNinaMomo)));
    sc.run(content, 100, story, 48, 4, 2, 0);
    t = drain(sc, story);
    CHECK(std::ranges::contains(t.warps, 65u));
    CHECK(std::ranges::contains(t.warps, 54u));
    CHECK(story.test(bof3::FieldStory::local_flag(4, 0x0c), 4, 0));
    CHECK(t.advanced);
    CHECK(story.chapter == 5u);
    CHECK(story.scenario == 5u);

    // SCENA05: Dump battle, Peco birth (JoinPeco), Garr match (JoinGarr), Wyndia World Map -> SCENA06!
    REQUIRE(sc.enter_chapter(content, 100, story, "area052", Vec2{147.f, 6.f}, 0, 3));
    t = drain(sc, story);
    CHECK_FALSE(t.battles.empty());
    sc.run(content, 100, story, 52, 5, 5, 33);
    t = drain(sc, story);
    CHECK(std::ranges::contains(t.party_ops, std::to_underlying(bof3::StoryPartyOp::JoinPeco)));
    CHECK(story.test(0x0209, 5, 0));
    story.conditions.push_back(bof3::FieldStory::local_flag(5, 0x32));
    REQUIRE(sc.enter_chapter(content, 100, story, "area045"));
    CHECK(sc.commit_pending_chapter_advance(content, story));
    CHECK(story.chapter == 6u);
    CHECK(story.scenario == 6u);

    // SCENA06: Maekyss Gorge (Bully/Stallion), Lighthouse Boss (Gazer), Beacon Light (flag 0x2c), Exit -> SCENA07!
    REQUIRE(sc.enter_chapter(content, 100, story, "area067", Vec2{29.f, 31.f}, 0, 3));
    t = drain(sc, story);
    CHECK_FALSE(t.battles.empty());
    story.conditions.push_back(bof3::FieldStory::local_flag(6, 39));
    REQUIRE(sc.enter_chapter(content, 100, story, "area077", Vec2{28.f, 5.f}, 0, 3));
    t = drain(sc, story);
    CHECK_FALSE(t.battles.empty());
    sc.run(content, 100, story, 77, 6, 15, 5);
    t = drain(sc, story);
    CHECK(story.test(0x022c, 6, 0));
    REQUIRE(sc.enter_chapter(content, 100, story, "area076"));
    CHECK(sc.commit_pending_chapter_advance(content, story));
    CHECK(story.chapter == 7u);
    CHECK(story.scenario == 7u);

    // SCENA07: Mt. Zublo Gisshan, Angel Tower Garr duel (defeat continues) -> timeskip to SCENA08!
    REQUIRE(sc.enter_chapter(content, 100, story, "area103", Vec2{74.f, 32.f}, 0, 3));
    t = drain(sc, story);
    CHECK_FALSE(t.battles.empty());
    CHECK(story.test(0x0203, 7, 0));
    REQUIRE(sc.enter_chapter(content, 100, story, "area085"));
    t = drain(sc, story);
    CHECK(story.test(0x0208, 7, 0));
    sc.run(content, 100, story, 85, 7, 6, 10);
    t = drain(sc, story, /*lose_battle=*/true);
    CHECK_FALSE(t.battles.empty());
    CHECK(std::ranges::contains(t.party_ops, std::to_underlying(bof3::StoryPartyOp::ResetToRyu)));
    CHECK(story.test(bof3::FieldStory::local_flag(7, 9), 7, 0));
    CHECK(std::ranges::contains(t.warps, 32u));
    CHECK(story.chapter == 8u);
    CHECK(story.scenario == 8u);

    // SCENA08: Adult awakening, Mikba checkpoint fight (PartyRyuNinaRei) -> SCENA09!
    story.conditions.push_back(bof3::FieldStory::local_flag(8, 0x14));
    REQUIRE(sc.enter_chapter(content, 100, story, "area043", Vec2{33.f, 16.f}, 0, 3));
    t = drain(sc, story);
    CHECK_FALSE(t.battles.empty());
    CHECK(std::ranges::contains(t.party_ops, std::to_underlying(bof3::StoryPartyOp::PartyRyuNinaRei)));
    CHECK(story.test(bof3::FieldStory::local_flag(8, 0x15), 8, 0));
    CHECK(t.advanced);
    CHECK(story.chapter == 9u);
    CHECK(story.scenario == 9u);

    // SCENA09: Hidden Factory Shroom boss, Angel Tower Garr door (step 0 -> flag 0x20; step 30 -> SCENA10)!
    REQUIRE(sc.enter_chapter(content, 100, story, "area119", Vec2{10.f, 2.f}, 0, 3));
    t = drain(sc, story);
    CHECK_FALSE(t.battles.empty());
    CHECK(story.test(0x021e, 9, 0));
    story.leader = 2u; // CHAR_ID_GARR
    REQUIRE(sc.enter_chapter(content, 100, story, "area082", Vec2{35.f, 61.f}, 0, 3));
    t = drain(sc, story);
    CHECK(story.test(0x0220, 9, 0));
    REQUIRE(sc.enter_chapter(content, 100, story, "area082", Vec2{35.f, 65.f}, 0, 3));
    t = drain(sc, story);
    CHECK(story.test(bof3::FieldStory::local_flag(9, 0x21), 9, 0));
    CHECK(t.advanced);
    CHECK(story.chapter == 10u);
    CHECK(story.scenario == 10u);

    // SCENA10: Angler fight (Scene 5), Gaist duel (Scene 13), Sea Voyage (Scene 7 step 19 -> SCENA11)!
    sc.run(content, 100, story, 75, 10, 5, 0);
    t = drain(sc, story);
    CHECK_FALSE(t.battles.empty());
    CHECK(story.test(0x0202, 10, 0));
    story.conditions.push_back(bof3::FieldStory::local_flag(10, 0x3b));
    REQUIRE(sc.enter_chapter(content, 100, story, "area120", Vec2{37.f, 116.5f}, 5, 3));
    t = drain(sc, story);
    CHECK_FALSE(t.battles.empty());
    CHECK(story.test(0x023c, 10, 0));
    CHECK(story.test(0x023d, 10, 0));
    sc.run(content, 100, story, 128, 10, 7, 15);
    t = drain(sc, story);
    CHECK(std::ranges::contains(t.warps, 121u));
    CHECK(story.chapter == 11u);
    CHECK(story.scenario == 11u);

    // SCENA11: Steel Beach Map boat arrive + Mariner Voyage End (Scene 9 step 5 -> warp 121 -> SCENA12)!
    REQUIRE(sc.enter_chapter(content, 100, story, "area121", Vec2{22.f, 10.f}, 0, 3));
    t = drain(sc, story);
    sc.run(content, 100, story, 101, 11, 9, 5);
    t = drain(sc, story);
    CHECK(std::ranges::contains(t.warps, 121u));
    CHECK(story.chapter == 12u);
    CHECK(story.scenario == 12u);

    // SCENA12: Black Ship Ammonite boss (Scene 9 step 10 -> battle; step 33 -> warp Kombinat 126 -> SCENA13)!
    REQUIRE(sc.enter_chapter(content, 100, story, "area134", Vec2{32.f, 37.f}, 0, 3));
    t = drain(sc, story);
    CHECK(story.test(0x0201, 12, 0));
    CHECK_FALSE(t.battles.empty());
    REQUIRE(sc.enter_chapter(content, 100, story, "area134", Vec2{46.5f, 41.5f}, 0, 3));
    t = drain(sc, story);
    CHECK(std::ranges::contains(t.warps, 126u));
    CHECK(story.test(bof3::FieldStory::local_flag(12, 0x3f), 12, 0));
    CHECK(story.chapter == 13u);
    CHECK(story.scenario == 13u);

    // SCENA13: Dragnier Elder boss (Scene 7 step 20 -> flag 0x1a) + Dragnier Exit (Scene 8 step 8 -> SCENA14)!
    sc.run(content, 100, story, 144, 13, 7, 20);
    t = drain(sc, story);
    CHECK_FALSE(t.battles.empty());
    CHECK(story.test(0x021a, 13, 0));
    sc.run(content, 100, story, 143, 13, 8, 8);
    t = drain(sc, story);
    CHECK(std::ranges::contains(t.warps, 151u));
    CHECK(story.test(bof3::FieldStory::local_flag(13, 0x1e), 13, 0));
    CHECK(t.advanced);
    CHECK(story.chapter == 14u);
    CHECK(story.scenario == 14u);

    // SCENA14: Desert Manmo (Scene 2), Ryu Dream Dragon Lord (Scene 7 step 10 -> flag 0x1f, step 30 -> SCENA15)!
    sc.run(content, 100, story, 191, 14, 2, 0);
    t = drain(sc, story);
    CHECK_FALSE(t.battles.empty());
    CHECK(story.test(0x0204, 14, 0));
    REQUIRE(sc.enter_chapter(content, 100, story, "area142", Vec2{43.f, 39.f}, 3, 3));
    t = drain(sc, story);
    CHECK_FALSE(t.battles.empty());
    CHECK(story.test(0x021f, 14, 0));
    CHECK(std::ranges::contains(t.warps, 172u));
    sc.run(content, 100, story, 172, 14, 7, 30);
    t = drain(sc, story);
    CHECK(story.test(bof3::FieldStory::local_flag(14, 0x31), 14, 0));
    CHECK(t.advanced);
    CHECK(story.chapter == 15u);
    CHECK(story.scenario == 15u);

    // SCENA15: Final Boss Myria (Scene 6) -> skips alternate intro (16) -> SCENA17 Epilogue / Clear Save!
    sc.run(content, 100, story, 174, 15, 6, 0);
    t = drain(sc, story);
    CHECK_FALSE(t.battles.empty());
    CHECK(story.chapter == 17u);
    CHECK(story.scenario == 17u);

    // SCENA16 (Title Intro), SCENA17 (Epilogue/Credits/Clear Save), SCENA18, SCENA19 + 5 scenario effect overlays.
    CHECK(content.campaign.chapters.size() == 20u);
    for (u32 ov = 16u; ov < 20u; ++ov) {
        CHECK(content.campaign.chapters[ov].id == std::format("scena{:02}", ov));
        CHECK_FALSE(content.campaign.chapters[ov].scenes.empty());
    }
    for (const char* eff : {"bin/scenario/sce10eff.emi", "bin/scenario/sce15ef0.emi", "bin/scenario/sce15ef1.emi",
                            "bin/scenario/sce15ef2.emi", "bin/scenario/sce15ef3.emi"}) {
        const auto archive = read_archive(disc, eff);
        CHECK_FALSE(archive.entries.empty());
    }
}

} // namespace
