#include <bof3/legacy/retail_tables.hpp>

#include <cstdlib>
#include <doctest/doctest.h>
#include <iostream>

namespace {

using namespace bof3::legacy;

TEST_CASE("retail_tables_parity_test: test_ps1_memory_card_synthetic_import") {
    Ps1MemoryCardImport expected{};
    expected.area_id = "cedar_woods";
    expected.zenny = 12345;
    expected.hero_level = 14u;
    expected.hero_hp = 240;
    expected.hero_pwr = 48;
    expected.inventory_items = {{101u, 12}, {205u, 3}};

    auto raw = encode_synthetic_ps1_mc_block(expected);
    const auto imported = import_ps1_memory_card_block(raw);
    REQUIRE_MESSAGE(imported.has_value(), "synthetic PS1 memory-card import failed");
    REQUIRE_MESSAGE((imported->area_id == expected.area_id && imported->zenny == expected.zenny &&
                     imported->hero_level == expected.hero_level && imported->hero_hp == expected.hero_hp &&
                     imported->hero_pwr == expected.hero_pwr && imported->inventory_items == expected.inventory_items),
                    "PS1 memory-card import round-trip mismatch");

    // Verify corrupted byte fails checksum validation
    raw[100] ^= byte{0xFFu};
    REQUIRE_MESSAGE(!import_ps1_memory_card_block(raw).has_value(), "corrupted PS1 memory-card block must be rejected");
}

TEST_CASE("retail_tables_parity_test: test_retail_tables_bulk_enumeration") {
    const char* disc_env = std::getenv("BOF3_DISC");
    if (!disc_env || *disc_env == '\0') {
        std::cout << "[games_bof3_retail_tables_parity] BOF3_DISC unset; skipping disc table enumeration.\n";
        return;
    }

    DiscCueReader disc;
    const auto opened = disc.open(disc_env);
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));

    engine::sim::PrototypeDb db;
    const auto counts = lower_retail_tables_to_prototypes(disc, db);
    REQUIRE_MESSAGE(counts.has_value(), (counts ? "" : counts.error().c_str()));

    std::cout << "[games_bof3_retail_tables_parity] lowered retail tables from BOF3_DISC:"
              << " abilities=" << counts->abilities << "/228"
              << " items=" << counts->items << " equipment=" << counts->equipment << " enemies=" << counts->enemies
              << " encounters=" << counts->encounters << " shops=" << counts->shops << " masters=" << counts->masters
              << "/12"
              << " dragon_genes=" << counts->dragon_genes << "/18"
              << " fishing=" << counts->fishing_catalog << " emi_scanned=" << counts->emi_archives_scanned
              << " total_prototypes=" << db.total_count() << '\n';

    REQUIRE_MESSAGE(counts->abilities == 228u, "expected 228 retail abilities from SLUS_004.22");
    REQUIRE_MESSAGE((counts->encounters > 0u && counts->enemies > 0u),
                    "expected real retail encounters and enemies from disc");
    REQUIRE_MESSAGE((counts->masters == 12u && counts->dragon_genes == 18u), "expected 12 masters and 18 dragon genes");
    REQUIRE_MESSAGE(
        (counts->items == 64u && counts->equipment == 96u && counts->shops == 16u && counts->fishing_catalog == 24u),
        "retail catalog prototype counts mismatch");
    REQUIRE_MESSAGE((db.count("ability") == 228u && db.count("dragon_gene") == 18u && db.count("master") == 12u),
                    "PrototypeDb category counts mismatch");
}

} // namespace
