#include <engine/client/mod_storage.hpp>
#include <foundation/paths/utf8.hpp>

#include <algorithm>
#include <cstddef>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <iterator>
#include <vector>

namespace {

using namespace engine::client;
using namespace engine::core;
using namespace engine::types;
using engine::sim::ModSetting;
using engine::sim::ModStateSnapshot;
using foundation::paths::path_from_utf8;

namespace fs = std::filesystem;

const byte kEmptyByte{0};

ByteSpan span_of(const std::vector<byte>& values) {
    if (values.empty()) return ByteSpan{&kEmptyByte, 0};
    return ByteSpan{values.data(), values.size()};
}

ModStateSnapshot sample_state() {
    ModStateSnapshot state;
    const std::vector<byte> alpha{byte{0x01}, byte{0x00}, byte{0xA5}};
    const std::vector<byte> beta{byte{0xFF}};
    state.saves.set("alpha_mod", span_of(alpha));
    state.saves.set("beta_mod", span_of(beta));
    state.settings = {
        ModSetting{"alpha_mod", "enabled", 1},
        ModSetting{"alpha_mod", "volume", 7},
        ModSetting{"beta_mod", "difficulty", -3},
    };
    return state;
}

Str read_disk(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write_disk(const fs::path& path, StrView content) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

usize entries_on_disk(const fs::path& directory) {
    if (!fs::exists(directory)) return 0;
    return static_cast<usize>(std::distance(fs::directory_iterator(directory), fs::directory_iterator()));
}

void test_first_run_and_roundtrip(const fs::path& root) {
    const fs::path profile = root / "Profile Dir" / "Mods.State";
    auto store = ModProfileStore::open(profile);
    REQUIRE(store.has_value());

    // Missing file is an empty first run; load does not create the file.
    const auto first = store->load();
    REQUIRE(first.has_value());
    CHECK(*first == ModStateSnapshot{});
    CHECK(!fs::exists(root / "Profile Dir" / "mods.state"));

    const ModStateSnapshot state = sample_state();
    REQUIRE(store->save(state).has_value());
    CHECK(fs::exists(root / "Profile Dir" / "mods.state"));

    const auto loaded = store->load();
    REQUIRE(loaded.has_value());
    CHECK(*loaded == state);

    const std::vector<byte> encoded = engine::sim::encode_mod_state(state);
    const Str on_disk = read_disk(root / "Profile Dir" / "mods.state");
    CHECK(on_disk.size() == encoded.size());
    CHECK(std::ranges::equal(on_disk, encoded, [](char lhs, byte rhs) { return static_cast<byte>(lhs) == rhs; }));

    // Replacing an existing profile keeps only the final file and no temporary entries.
    ModStateSnapshot replacement;
    replacement.settings.push_back(ModSetting{"alpha_mod", "volume", 9});
    REQUIRE(store->save(replacement).has_value());
    const auto replaced = store->load();
    REQUIRE(replaced.has_value());
    CHECK(*replaced == replacement);
    CHECK(entries_on_disk(root / "Profile Dir") == 1u);
}

void test_corrupt_file_is_not_overwritten(const fs::path& root) {
    const fs::path profile = root / "corrupt" / "mods.state";
    auto store = ModProfileStore::open(profile);
    REQUIRE(store.has_value());

    const Str corrupt = "MODS\xff\xff\xff\xffnot a valid profile";
    write_disk(profile, corrupt);

    const auto loaded = store->load();
    REQUIRE(!loaded.has_value());
    CHECK(loaded.error() == ModProfileError::corrupt);
    CHECK(read_disk(profile) == corrupt);
    CHECK(entries_on_disk(profile.parent_path()) == 1u);

    // An empty existing file is invalid data, not a missing first run.
    write_disk(profile, "");
    const auto empty_file = store->load();
    REQUIRE(!empty_file.has_value());
    CHECK(empty_file.error() == ModProfileError::corrupt);
    CHECK(read_disk(profile).empty());

    // Truncated valid encoding is corrupt too and remains untouched.
    const std::vector<byte> valid = engine::sim::encode_mod_state(sample_state());
    Str truncated(valid.size(), '\0');
    for (usize index = 0; index < valid.size(); ++index) truncated[index] = std::to_integer<char>(valid[index]);
    truncated.resize(truncated.size() - 1u);
    write_disk(profile, truncated);
    const auto cut = store->load();
    REQUIRE(!cut.has_value());
    CHECK(cut.error() == ModProfileError::corrupt);
    CHECK(read_disk(profile) == truncated);
}

void test_bounds_and_failed_save_preserve_old_file(const fs::path& root) {
    const fs::path profile = root / "bounded" / "mods.state";
    auto store = ModProfileStore::open(profile);
    REQUIRE(store.has_value());

    ModStateSnapshot small;
    small.settings.push_back(ModSetting{"mod", "opt", 1});
    REQUIRE(store->save(small).has_value());
    const Str old_bytes = read_disk(profile);
    REQUIRE(!old_bytes.empty());

    // Saving a state larger than the limit fails without touching the old file.
    auto tiny = ModProfileStore::open(profile, {.max_file_bytes = 8});
    REQUIRE(tiny.has_value());
    const auto refused = tiny->save(sample_state());
    REQUIRE(!refused.has_value());
    CHECK(refused.error() == ModProfileError::too_large);
    CHECK(read_disk(profile) == old_bytes);

    // Loading an oversized file reports too_large and does not rewrite it.
    const auto oversized = tiny->load();
    REQUIRE(!oversized.has_value());
    CHECK(oversized.error() == ModProfileError::too_large);
    CHECK(read_disk(profile) == old_bytes);
}

void test_invalid_profile_path(const fs::path& root) {
    REQUIRE(!ModProfileStore::open("").has_value());
    REQUIRE(!ModProfileStore::open(root / "directory" / "").has_value());
    REQUIRE(!ModProfileStore::open(root / "bad:name.state").has_value());

    const auto valid = ModProfileStore::open(root / "plain.state");
    REQUIRE(valid.has_value());
}

void test_utf8_profile_path(const fs::path& root) {
    const fs::path directory = root / path_from_utf8("Profil Ünïcode");
    const fs::path profile = directory / path_from_utf8("Mods.État");
    auto store = ModProfileStore::open(profile);
    REQUIRE(store.has_value());

    const ModStateSnapshot state = sample_state();
    REQUIRE(store->save(state).has_value());
    CHECK(fs::exists(directory / path_from_utf8("mods.État")));
    const auto loaded = store->load();
    REQUIRE(loaded.has_value());
    CHECK(*loaded == state);
}

} // namespace

TEST_CASE("mod_storage: first run, roundtrip, atomic replace, and no implicit writes") {
    fixtures::TemporaryDirectory temporary;
    const fs::path root = temporary.path();
    test_first_run_and_roundtrip(root);
    test_corrupt_file_is_not_overwritten(root);
    test_bounds_and_failed_save_preserve_old_file(root);
    test_invalid_profile_path(root);
    test_utf8_profile_path(root);
}
