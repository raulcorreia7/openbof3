#include <bof3/legacy/retail_adapter.hpp>
#include <bof3/legacy/script_lowerer.hpp>
#include <content/retail/emi.hpp>
#include <engine/sim/luau_host.hpp>

#include <atomic>
#include <cstdlib>
#include <doctest/doctest.h>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace bof3::legacy;

TEST_CASE("script_lowerer_parity_test: test_synthetic_lowering_and_execution") {
    const std::vector<std::byte> sample_blob{
        std::byte{0x01}, std::byte{0x05}, std::byte{0x00}, std::byte{0x00}, std::byte{0x02}, std::byte{0x0A},
        std::byte{0x00}, std::byte{0x00}, std::byte{0x03}, std::byte{0x02}, std::byte{0x00}, std::byte{0x00},
    };
    const auto lowered = lower_retail_scenario_blob("synthetic_scena00", sample_blob);
    REQUIRE_MESSAGE(!lowered.ir.ops.empty(), "lowered IR must be non-empty");
    const auto syntax = engine::sim::LuauHost::validate_luau_syntax(lowered.luau_source);
    REQUIRE_MESSAGE(syntax.has_value(), (syntax ? "" : syntax.error().message.c_str()));

    bof3::FlagStore flags;
    bof3::ScenarioScheduler scheduler;
    scheduler.start(lowered.ir);
    bof3::ScenarioContext ctx;
    ctx.flags = &flags;
    scheduler.step(ctx);
    REQUIRE_MESSAGE(scheduler.all_finished(), "lowered synthetic IR should finish cleanly");
    REQUIRE_MESSAGE((ctx.played_sounds.size() == 1u && ctx.spawned_actors.size() == 1u),
                    "lowered IR ops did not execute");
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

    REQUIRE_MESSAGE(total_failed == 0u, "one or more retail scripts failed lowering or Luau syntax validation");
    REQUIRE_MESSAGE(total_lowered >= 25u, "expected >= 25 retail scripts lowered from BOF3_DISC");
    REQUIRE_MESSAGE(total_valid == total_lowered, "every lowered script must emit valid Luau syntax");
}

} // namespace
