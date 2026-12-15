#include <engine/core/format_adapters.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/lru_cache.hpp>
#include <engine/core/perf_config.hpp>
#include <engine/core/vfs.hpp>

#include <chrono>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <thread>

namespace {

using namespace engine::core;
using namespace engine::core::literals;

// Valid 1x1 RGBA PNG (67 bytes).
constexpr u8 kValidPng1x1[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
    0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
    0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

TEST_CASE("perf_primitives: RuntimePerfConfig clamps non-vanilla toggles in deterministic/vanilla modes") {
    auto cfg = RuntimePerfConfig::fluid(240u);
    CHECK(cfg.high_hz_interpolation);
    CHECK(cfg.late_latch_input);
    CHECK(cfg.async_save_compression);
    CHECK(cfg.predictive_prefetch);
    CHECK(cfg.mod_live_reload);
    CHECK(cfg.present_hz == 240u);

    cfg.deterministic_mode = true;
    const auto det = cfg.effective();
    CHECK_FALSE(det.high_hz_interpolation);
    CHECK_FALSE(det.late_latch_input);
    CHECK_FALSE(det.async_save_compression);
    CHECK_FALSE(det.predictive_prefetch);
    CHECK_FALSE(det.mod_live_reload);
    CHECK(det.present_hz == 60u);

    auto van = RuntimePerfConfig::fluid(144u);
    van.vanilla_mode = true;
    const auto eff = van.effective();
    CHECK_FALSE(eff.high_hz_interpolation);
    CHECK_FALSE(eff.late_latch_input);
    CHECK_FALSE(eff.async_save_compression);
    CHECK_FALSE(eff.predictive_prefetch);
    CHECK_FALSE(eff.mod_live_reload);
    CHECK(eff.present_hz == 60u);

    // Hardware-aware default cache sizing (RPi3 <= 2 GB tight budget vs Steam Deck / desktop generous budget).
    constexpr usize kMiB = usize{1024} * 1024u;
    CHECK(RuntimePerfConfig::default_cache_budget_for_ram_mb(0u) == 16u * kMiB);
    CHECK(RuntimePerfConfig::default_cache_budget_for_ram_mb(1024u) == 4u * kMiB);
    CHECK(RuntimePerfConfig::default_cache_budget_for_ram_mb(2048u) == 4u * kMiB);
    CHECK(RuntimePerfConfig::default_cache_budget_for_ram_mb(4096u) == 16u * kMiB);
    CHECK(RuntimePerfConfig::default_cache_budget_for_ram_mb(8192u) == 32u * kMiB);
    CHECK(RuntimePerfConfig::default_cache_budget_for_ram_mb(16384u) == 64u * kMiB);
    CHECK(RuntimePerfConfig::default_cache_budget_for_ram_mb(32768u) == 64u * kMiB);

    const auto rpi3 = RuntimePerfConfig{}.with_system_ram_mb(1024u).effective();
    CHECK(rpi3.lru_cache_budget_bytes == 4u * kMiB);
    CHECK(rpi3.texture_cache_budget_bytes == 4u * kMiB);

    const auto deck = RuntimePerfConfig::fluid(90u).with_system_ram_mb(16384u).effective();
    CHECK(deck.lru_cache_budget_bytes == 64u * kMiB);
    CHECK(deck.texture_cache_budget_bytes == 64u * kMiB);
}

TEST_CASE("perf_primitives: BoundedLruCache enforces O(1) MRU and dual entry+byte budgets") {
    BoundedLruCache<u32, u32> cache{4u, 300u};
    CHECK(cache.put(1u, 10u, 100u));
    CHECK(cache.put(2u, 20u, 100u));
    CHECK(cache.put(3u, 30u, 100u));
    CHECK(cache.size() == 3u);
    CHECK(cache.bytes_used() == 300u);

    // Touch key 1 so key 2 becomes LRU victim.
    REQUIRE(cache.find(1u) != nullptr);
    CHECK(*cache.find(1u) == 10u);

    // Inserting key 4 (100 bytes) must evict key 2 to stay <= 300 bytes.
    CHECK(cache.put(4u, 40u, 100u));
    CHECK_FALSE(cache.contains(2u));
    CHECK(cache.contains(1u));
    CHECK(cache.contains(3u));
    CHECK(cache.contains(4u));
    CHECK(cache.bytes_used() == 300u);

    // Oversized item (> max_bytes) is rejected without corrupting cache.
    CHECK_FALSE(cache.put(99u, 990u, 500u));
    CHECK(cache.size() == 3u);

    const auto st = cache.stats();
    CHECK(st.hits >= 2u);
    CHECK(st.evictions == 1u);
}

TEST_CASE("perf_primitives: AsyncTextureDecoder decodes off-thread with Wuffs/stb and invalidates cleanly") {
    JobSystem jobs{2u};
    AsyncTextureDecoder decoder{jobs, 16u, usize{1024} * 1024};

    std::vector<byte> png(sizeof(kValidPng1x1));
    std::memcpy(png.data(), kValidPng1x1, sizeof(kValidPng1x1));

    CHECK(decoder.prefetch_png("mod.tex.hero"_id, png));
    // Duplicate in-flight or cached request deduplicates.
    auto img = decoder.wait_for("mod.tex.hero"_id);
    REQUIRE(img != nullptr);
    CHECK(img->width == 1u);
    CHECK(img->height == 1u);
    CHECK(img->rgba8.size() == 4u);

    CHECK_FALSE(decoder.prefetch_png("mod.tex.hero"_id, png));
    CHECK(decoder.try_get("mod.tex.hero"_id) != nullptr);

    // Live-reload invalidation removes cached texture so next prefetch re-decodes.
    CHECK(decoder.invalidate("mod.tex.hero"_id));
    CHECK(decoder.try_get("mod.tex.hero"_id) == nullptr);
    CHECK(decoder.stats().completed_decodes == 1u);
}

TEST_CASE("perf_primitives: PollingFileWatcher classifies and detects mod scripts, textures, and locales") {
    CHECK(classify_watched_path("scripts/control.luau") == WatchAssetKind::Script);
    CHECK(classify_watched_path("textures/hero.png") == WatchAssetKind::Texture);
    CHECK(classify_watched_path("locales/en.toml") == WatchAssetKind::Locale);
    CHECK(classify_watched_path("data/items.toml") == WatchAssetKind::Data);

    namespace fs = std::filesystem;
    const fs::path root =
        fs::temp_directory_path() /
        ("openbof_watch_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root / "scripts");
    fs::create_directories(root / "locales");
    {
        std::ofstream(root / "scripts/control.luau") << "return 1\n";
        std::ofstream(root / "locales/en.toml") << "hello = \"world\"\n";
    }

    auto watcher = make_polling_file_watcher(0u);
    REQUIRE(watcher->watch_directory(root.string()));
    CHECK(watcher->poll_changes().empty());

    // Modify script and create texture.
    {
        std::ofstream(root / "scripts/control.luau") << "return 2 -- edited\n";
        std::ofstream(root / "hero.png", std::ios::binary) << "PNGDATA";
    }
    const auto changes = watcher->poll_changes();
    REQUIRE(changes.size() == 2u);
    bool saw_script = false;
    bool saw_tex = false;
    for (const auto& ev : changes) {
        if (ev.path == "scripts/control.luau" && ev.kind == WatchAssetKind::Script && !ev.removed) saw_script = true;
        if (ev.path == "hero.png" && ev.kind == WatchAssetKind::Texture && !ev.removed) saw_tex = true;
    }
    CHECK(saw_script);
    CHECK(saw_tex);

    // Remove locale file.
    fs::remove(root / "locales/en.toml");
    const auto removed = watcher->poll_changes();
    REQUIRE(removed.size() == 1u);
    CHECK(removed[0].path == "locales/en.toml");
    CHECK(removed[0].kind == WatchAssetKind::Locale);
    CHECK(removed[0].removed);

    watcher->stop();
    fs::remove_all(root);
}

} // namespace
