#include <bof3/legacy/retail_adapter.hpp>
#include <content/retail/area.hpp>
#include <content/retail/cells.hpp>
#include <content/retail/emi.hpp>

#include <atomic>
#include <cstdlib>
#include <doctest/doctest.h>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace bof3::legacy;

TEST_CASE("areas_enumerating_parity_test: test_all_retail_areas_bulk_enumeration") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || *disc_env == '\0') {
        std::cout << "[games_bof3_areas_enumerating_parity] BOF3_DISC unset; skipping disc area enumeration.\n";
        return;
    }

    DiscCueReader disc;
    const auto opened = disc.open(disc_env);
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));

    const auto all_emis = disc.list_files(".emi");
    std::vector<DiscFileEntry> area_emis;
    for (const auto& e : all_emis) {
        if (e.path.contains("area")) {
            area_emis.push_back(e);
        }
    }
    REQUIRE_MESSAGE(area_emis.size() >= 200u, "expected >= 200 area*.emi archives on retail BOF3 disc");

    engine::core::JobSystem jobs(4);
    std::atomic<usize> areas_enumerated{0};
    std::atomic<usize> maps_decoded{0};
    std::atomic<usize> cells_decoded{0};
    std::atomic<usize> failed{0};

    jobs.parallel_for(static_cast<u32>(area_emis.size()), 8u, [&](u32 start, u32 end, u32) {
        for (u32 idx = start; idx < end; ++idx) {
            const auto raw = disc.read_file(area_emis[idx].path);
            if (!raw) {
                failed.fetch_add(1u, std::memory_order_relaxed);
                continue;
            }
            try {
                const auto archive = content::retail::parse_emi(*raw);
                if (archive.entries.empty()) {
                    failed.fetch_add(1u, std::memory_order_relaxed);
                    continue;
                }
                areas_enumerated.fetch_add(1u, std::memory_order_relaxed);
                for (const auto& sub : archive.entries) {
                    if (sub.payload.size() == 10000u) {
                        try {
                            const auto grid = content::retail::parse_cells(sub.payload);
                            if (!grid.values.empty()) {
                                cells_decoded.fetch_add(1u, std::memory_order_relaxed);
                            }
                        } catch (const std::exception& ignored) {
                            (void)ignored;
                        }
                    } else if (sub.payload.size() >= 64u) {
                        try {
                            const auto map = content::retail::parse_area(sub.payload);
                            if (map.layout().width > 0u && map.layout().height > 0u) {
                                maps_decoded.fetch_add(1u, std::memory_order_relaxed);
                                cells_decoded.fetch_add(map.layout().cells.size(), std::memory_order_relaxed);
                            }
                        } catch (const std::exception& ignored) {
                            (void)ignored;
                        }
                    }
                }
            } catch (const std::exception&) {
                failed.fetch_add(1u, std::memory_order_relaxed);
            }
        }
    });

    const usize total_areas = areas_enumerated.load(std::memory_order_relaxed);
    const usize total_maps = maps_decoded.load(std::memory_order_relaxed);
    const usize total_cells = cells_decoded.load(std::memory_order_relaxed);
    const usize total_failed = failed.load(std::memory_order_relaxed);

    std::cout << "[games_bof3_areas_enumerating_parity] areas_enumerated=" << total_areas << "/" << area_emis.size()
              << " maps_decoded=" << total_maps << " cells_decoded=" << total_cells << " failed=" << total_failed
              << '\n';

    REQUIRE_MESSAGE(total_failed == 0u, "one or more retail area EMIs failed to decode");
    REQUIRE_MESSAGE(total_areas == area_emis.size(), "not all retail area EMIs were enumerated");
    REQUIRE_MESSAGE(total_maps >= 180u, "expected >= 180 decoded retail area maps");
}

} // namespace
