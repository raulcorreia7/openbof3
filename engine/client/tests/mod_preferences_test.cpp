#include <engine/client/mod_preferences.hpp>

#include <algorithm>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace engine::client;
using namespace engine::types;
using engine::sim::ModSetting;
using engine::sim::ModStateSnapshot;

namespace fs = std::filesystem;

const byte kEmptyByte{0};

ByteSpan span_of(const std::vector<byte>& values) {
    if (values.empty()) return ByteSpan{&kEmptyByte, 0};
    return ByteSpan{values.data(), values.size()};
}

std::string read_disk(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write_disk(const fs::path& path, std::string_view content) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

void write_state(const fs::path& path, const ModStateSnapshot& state) {
    const std::vector<byte> bytes = engine::sim::encode_mod_state(state);
    std::string text(bytes.size(), '\0');
    std::ranges::transform(bytes, text.begin(), [](byte value) { return static_cast<char>(value); });
    write_disk(path, text);
}

ModStateSnapshot load_state(const fs::path& path) {
    auto store = ModProfileStore::open(path);
    REQUIRE(store.has_value());
    auto loaded = store->load();
    REQUIRE(loaded.has_value());
    return *loaded;
}

usize entries_on_disk(const fs::path& directory) {
    if (!fs::exists(directory)) return 0;
    return static_cast<usize>(std::distance(fs::directory_iterator(directory), fs::directory_iterator()));
}

void test_disabled_and_first_run(const fs::path& root) {
    auto disabled = ModPreferences::open("");
    REQUIRE(disabled.has_value());
    CHECK(!disabled->persistent());
    CHECK(disabled->settings().empty());
    const std::vector<ModSetting> disabled_settings{ModSetting{"mod", "opt", 1}};
    REQUIRE(disabled->save(disabled_settings).has_value());

    const fs::path profile_dir = root / "Profile Dir";
    const fs::path profile = profile_dir / "mods.bin";
    auto prefs = ModPreferences::open(profile_dir.string());
    REQUIRE(prefs.has_value());
    CHECK(prefs->persistent());
    CHECK(prefs->settings().empty());
    CHECK(!fs::exists(profile));

    // An unchanged empty save does not create the profile file.
    REQUIRE(prefs->save({}).has_value());
    CHECK(!fs::exists(profile));

    const std::vector<ModSetting> initial{ModSetting{"mod", "opt", 1}};
    REQUIRE(prefs->save(initial).has_value());
    CHECK(load_state(profile).settings == initial);
    CHECK(std::ranges::equal(prefs->settings(), initial));
}

void test_roundtrip_preserves_game_blobs_and_skips_unchanged(const fs::path& root) {
    const fs::path profile_dir = root / "Roundtrip";
    const fs::path profile = profile_dir / "mods.bin";
    ModStateSnapshot seed;
    const std::vector<byte> game_save{byte{0x00}, byte{0xFF}, byte{0x7A}};
    seed.saves.set("game_mod", span_of(game_save));
    seed.settings = {
        ModSetting{"alpha_mod", "enabled", 1},
        ModSetting{"alpha_mod", "volume", 7},
        ModSetting{"beta_mod", "difficulty", -3},
    };
    write_state(profile, seed);

    auto prefs = ModPreferences::open(profile_dir.string());
    REQUIRE(prefs.has_value());
    CHECK(std::ranges::equal(prefs->settings(), seed.settings));

    // Reordered but equal settings leave the file byte-for-byte unchanged.
    const std::string before = read_disk(profile);
    const std::vector<ModSetting> reordered{seed.settings[2], seed.settings[1], seed.settings[0]};
    REQUIRE(prefs->save(reordered).has_value());
    CHECK(read_disk(profile) == before);

    const std::vector<ModSetting> current{
        ModSetting{"alpha_mod", "volume", 9},
        ModSetting{"alpha_mod", "enabled", 1},
        ModSetting{"beta_mod", "difficulty", -3},
    };
    REQUIRE(prefs->save(current).has_value());

    const ModStateSnapshot saved = load_state(profile);
    CHECK(saved.saves.blobs == seed.saves.blobs);
    const std::vector<ModSetting> expected{current[1], current[0], current[2]};
    CHECK(saved.settings == expected);
    CHECK(std::ranges::equal(prefs->settings(), expected));
    CHECK(entries_on_disk(profile_dir) == 1u);

    // Saving the same values again does not rewrite the profile.
    const std::string updated = read_disk(profile);
    REQUIRE(prefs->save(expected).has_value());
    CHECK(read_disk(profile) == updated);
}

void test_corrupt_and_invalid_profiles_are_untouched(const fs::path& root) {
    const fs::path corrupt_dir = root / "Corrupt";
    const fs::path corrupt = corrupt_dir / "mods.bin";
    write_disk(corrupt, "MODS\xff\xff\xff\xffnot a valid profile");
    const std::string corrupt_bytes = read_disk(corrupt);

    auto failed = ModPreferences::open(corrupt_dir.string());
    REQUIRE(!failed.has_value());
    CHECK(failed.error() == ModProfileError::corrupt);
    CHECK(read_disk(corrupt) == corrupt_bytes);

    // External corruption after opening also fails save without overwriting.
    const fs::path late_dir = root / "LateCorrupt";
    const fs::path late = late_dir / "mods.bin";
    ModStateSnapshot seed;
    seed.settings = {ModSetting{"mod", "opt", 1}};
    write_state(late, seed);
    auto prefs = ModPreferences::open(late_dir.string());
    REQUIRE(prefs.has_value());
    write_disk(late, corrupt_bytes);
    const std::vector<ModSetting> late_next{ModSetting{"mod", "opt", 2}};
    const auto late_save = prefs->save(late_next);
    REQUIRE(!late_save.has_value());
    CHECK(late_save.error() == ModProfileError::corrupt);
    CHECK(read_disk(late) == corrupt_bytes);
    CHECK(std::ranges::equal(prefs->settings(), seed.settings));

    const char nul[] = {'b', 'a', 'd', '\0', 'd', 'i', 'r'};
    auto invalid = ModPreferences::open(StrView{nul, sizeof(nul)});
    REQUIRE(!invalid.has_value());
    CHECK(invalid.error() == ModProfileError::invalid_path);
}

void test_failed_save_keeps_previous_baseline(const fs::path& root) {
    const fs::path profile_dir = root / "Bounded";
    const fs::path profile = profile_dir / "mods.bin";
    ModStateSnapshot seed;
    seed.settings = {ModSetting{"mod", "opt", 1}};
    write_state(profile, seed);
    const std::string before = read_disk(profile);

    const std::vector<byte> encoded = engine::sim::encode_mod_state(seed);
    auto prefs = ModPreferences::open(profile_dir.string(), {.max_file_bytes = encoded.size()});
    REQUIRE(prefs.has_value());
    CHECK(std::ranges::equal(prefs->settings(), seed.settings));

    const std::vector<ModSetting> oversized{ModSetting{std::string(256, 'x'), "opt", 2}};
    const auto refused = prefs->save(oversized);
    REQUIRE(!refused.has_value());
    CHECK(refused.error() == ModProfileError::too_large);
    CHECK(read_disk(profile) == before);
    CHECK(std::ranges::equal(prefs->settings(), seed.settings));

    // The old baseline still suppresses a no-op write after the failure.
    REQUIRE(prefs->save(seed.settings).has_value());
    CHECK(read_disk(profile) == before);
}

} // namespace

TEST_CASE("mod_preferences: isolated settings persistence preserves game-owned saves") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
    test_disabled_and_first_run(root);
    test_roundtrip_preserves_game_blobs_and_skips_unchanged(root);
    test_corrupt_and_invalid_profiles_are_untouched(root);
    test_failed_save_keeps_previous_baseline(root);
}

TEST_CASE("mod_preferences: save changes merge foreign blobs and detect a conflicting edit") {
    const fixtures::TemporaryDirectory temporary;
    const auto path = temporary.path() / "mods.bin";
    auto prefs = ModPreferences::open(temporary.path().string());
    REQUIRE(prefs);
    engine::sim::ModSaveStore mine;
    mine.blobs["worker"] = {byte{1}};
    ModStateSnapshot other;
    other.saves.blobs["foreign"] = {byte{2}};
    other.settings.push_back({"foreign", "mode", 7});
    write_state(path, other);
    REQUIRE(prefs->save_blobs(mine));
    auto saved = load_state(path);
    CHECK(saved.settings == other.settings);
    CHECK(saved.saves.blobs.at("worker") == mine.blobs.at("worker"));
    CHECK(saved.saves.blobs.at("foreign") == other.saves.blobs.at("foreign"));
    saved.saves.blobs["worker"] = {byte{3}};
    write_state(path, saved);
    mine.blobs["worker"] = {byte{4}};
    CHECK(prefs->save_blobs(mine).error() == ModProfileError::conflict);
    CHECK(load_state(path) == saved);
    write_disk(path, "bad");
    CHECK(prefs->save_blobs(mine).error() == ModProfileError::corrupt);
    CHECK(read_disk(path) == "bad");
}
