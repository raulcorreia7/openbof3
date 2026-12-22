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

using namespace client;
using namespace core;
using sim::ModSetting;
using sim::ModStateSnapshot;

namespace fs = std::filesystem;

const byte kEmptyByte{0};

ByteSpan SpanOf(const std::vector<byte>& values) {
    if (values.empty()) return ByteSpan{&kEmptyByte, 0};
    return ByteSpan{values.data(), values.size()};
}

std::string ReadDisk(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void WriteDisk(const fs::path& path, std::string_view content) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

void WriteState(const fs::path& path, const ModStateSnapshot& state) {
    const std::vector<byte> bytes = sim::EncodeModState(state);
    std::string text(bytes.size(), '\0');
    std::ranges::transform(bytes, text.begin(), [](byte value) { return static_cast<char>(value); });
    WriteDisk(path, text);
}

ModStateSnapshot LoadState(const fs::path& path) {
    auto store = ModProfileStore::Open(path);
    REQUIRE(store.has_value());
    auto loaded = store->Load();
    REQUIRE(loaded.has_value());
    return *loaded;
}

usize EntriesOnDisk(const fs::path& directory) {
    if (!fs::exists(directory)) return 0;
    return static_cast<usize>(std::distance(fs::directory_iterator(directory), fs::directory_iterator()));
}

void TestDisabledAndFirstRun(const fs::path& root) {
    auto disabled = ModPreferences::Open("");
    REQUIRE(disabled.has_value());
    CHECK(!disabled->Persistent());
    CHECK(disabled->Settings().empty());
    const std::vector<ModSetting> disabled_settings{ModSetting{"mod", "opt", 1}};
    REQUIRE(disabled->Save(disabled_settings).has_value());

    const fs::path profile_dir = root / "Profile Dir";
    const fs::path profile = profile_dir / "mods.bin";
    auto prefs = ModPreferences::Open(profile_dir.string());
    REQUIRE(prefs.has_value());
    CHECK(prefs->Persistent());
    CHECK(prefs->Settings().empty());
    CHECK(!fs::exists(profile));

    // An unchanged empty save does not create the profile file.
    REQUIRE(prefs->Save({}).has_value());
    CHECK(!fs::exists(profile));

    const std::vector<ModSetting> initial{ModSetting{"mod", "opt", 1}};
    REQUIRE(prefs->Save(initial).has_value());
    CHECK(LoadState(profile).settings == initial);
    CHECK(std::ranges::equal(prefs->Settings(), initial));
}

void TestRoundtripPreservesGameBlobsAndSkipsUnchanged(const fs::path& root) {
    const fs::path profile_dir = root / "Roundtrip";
    const fs::path profile = profile_dir / "mods.bin";
    ModStateSnapshot seed;
    const std::vector<byte> game_save{byte{0x00}, byte{0xFF}, byte{0x7A}};
    seed.saves.Set("game_mod", SpanOf(game_save));
    seed.settings = {
        ModSetting{"alpha_mod", "enabled", 1},
        ModSetting{"alpha_mod", "volume", 7},
        ModSetting{"beta_mod", "difficulty", -3},
    };
    WriteState(profile, seed);

    auto prefs = ModPreferences::Open(profile_dir.string());
    REQUIRE(prefs.has_value());
    CHECK(std::ranges::equal(prefs->Settings(), seed.settings));

    // Reordered but equal settings leave the file byte-for-byte unchanged.
    const std::string before = ReadDisk(profile);
    const std::vector<ModSetting> reordered{seed.settings[2], seed.settings[1], seed.settings[0]};
    REQUIRE(prefs->Save(reordered).has_value());
    CHECK(ReadDisk(profile) == before);

    const std::vector<ModSetting> current{
        ModSetting{"alpha_mod", "volume", 9},
        ModSetting{"alpha_mod", "enabled", 1},
        ModSetting{"beta_mod", "difficulty", -3},
    };
    REQUIRE(prefs->Save(current).has_value());

    const ModStateSnapshot saved = LoadState(profile);
    CHECK(saved.saves.blobs == seed.saves.blobs);
    const std::vector<ModSetting> expected{current[1], current[0], current[2]};
    CHECK(saved.settings == expected);
    CHECK(std::ranges::equal(prefs->Settings(), expected));
    CHECK(EntriesOnDisk(profile_dir) == 1u);

    // Saving the same values again does not rewrite the profile.
    const std::string updated = ReadDisk(profile);
    REQUIRE(prefs->Save(expected).has_value());
    CHECK(ReadDisk(profile) == updated);
}

void TestCorruptAndInvalidProfilesAreUntouched(const fs::path& root) {
    const fs::path corrupt_dir = root / "Corrupt";
    const fs::path corrupt = corrupt_dir / "mods.bin";
    WriteDisk(corrupt, "MODS\xff\xff\xff\xffnot a valid profile");
    const std::string corrupt_bytes = ReadDisk(corrupt);

    auto failed = ModPreferences::Open(corrupt_dir.string());
    REQUIRE(!failed.has_value());
    CHECK(failed.error() == ModProfileError::Corrupt);
    CHECK(ReadDisk(corrupt) == corrupt_bytes);

    // External corruption after opening also fails save without overwriting.
    const fs::path late_dir = root / "LateCorrupt";
    const fs::path late = late_dir / "mods.bin";
    ModStateSnapshot seed;
    seed.settings = {ModSetting{"mod", "opt", 1}};
    WriteState(late, seed);
    auto prefs = ModPreferences::Open(late_dir.string());
    REQUIRE(prefs.has_value());
    WriteDisk(late, corrupt_bytes);
    const std::vector<ModSetting> late_next{ModSetting{"mod", "opt", 2}};
    const auto late_save = prefs->Save(late_next);
    REQUIRE(!late_save.has_value());
    CHECK(late_save.error() == ModProfileError::Corrupt);
    CHECK(ReadDisk(late) == corrupt_bytes);
    CHECK(std::ranges::equal(prefs->Settings(), seed.settings));

    const char nul[] = {'b', 'a', 'd', '\0', 'd', 'i', 'r'};
    auto invalid = ModPreferences::Open(StrView{nul, sizeof(nul)});
    REQUIRE(!invalid.has_value());
    CHECK(invalid.error() == ModProfileError::InvalidPath);
}

void TestFailedSaveKeepsPreviousBaseline(const fs::path& root) {
    const fs::path profile_dir = root / "Bounded";
    const fs::path profile = profile_dir / "mods.bin";
    ModStateSnapshot seed;
    seed.settings = {ModSetting{"mod", "opt", 1}};
    WriteState(profile, seed);
    const std::string before = ReadDisk(profile);

    const std::vector<byte> encoded = sim::EncodeModState(seed);
    auto prefs = ModPreferences::Open(profile_dir.string(), {.max_file_bytes = encoded.size()});
    REQUIRE(prefs.has_value());
    CHECK(std::ranges::equal(prefs->Settings(), seed.settings));

    const std::vector<ModSetting> oversized{ModSetting{std::string(256, 'x'), "opt", 2}};
    const auto refused = prefs->Save(oversized);
    REQUIRE(!refused.has_value());
    CHECK(refused.error() == ModProfileError::TooLarge);
    CHECK(ReadDisk(profile) == before);
    CHECK(std::ranges::equal(prefs->Settings(), seed.settings));

    // The old baseline still suppresses a no-op write after the failure.
    REQUIRE(prefs->Save(seed.settings).has_value());
    CHECK(ReadDisk(profile) == before);
}

} // namespace

TEST_CASE("mod_preferences: isolated settings persistence preserves game-owned saves") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    TestDisabledAndFirstRun(root);
    TestRoundtripPreservesGameBlobsAndSkipsUnchanged(root);
    TestCorruptAndInvalidProfilesAreUntouched(root);
    TestFailedSaveKeepsPreviousBaseline(root);
}

TEST_CASE("mod_preferences: save changes merge foreign blobs and detect a conflicting edit") {
    const fixtures::TemporaryDirectory temporary;
    const auto path = temporary.Path() / "mods.bin";
    auto prefs = ModPreferences::Open(temporary.Path().string());
    REQUIRE(prefs);
    sim::ModSaveStore mine;
    mine.blobs["worker"] = {byte{1}};
    ModStateSnapshot other;
    other.saves.blobs["foreign"] = {byte{2}};
    other.settings.push_back({"foreign", "mode", 7});
    WriteState(path, other);
    REQUIRE(prefs->SaveBlobs(mine));
    auto saved = LoadState(path);
    CHECK(saved.settings == other.settings);
    CHECK(saved.saves.blobs.at("worker") == mine.blobs.at("worker"));
    CHECK(saved.saves.blobs.at("foreign") == other.saves.blobs.at("foreign"));
    saved.saves.blobs["worker"] = {byte{3}};
    WriteState(path, saved);
    mine.blobs["worker"] = {byte{4}};
    CHECK(prefs->SaveBlobs(mine).error() == ModProfileError::Conflict);
    CHECK(LoadState(path) == saved);
    WriteDisk(path, "bad");
    CHECK(prefs->SaveBlobs(mine).error() == ModProfileError::Corrupt);
    CHECK(ReadDisk(path) == "bad");
}
