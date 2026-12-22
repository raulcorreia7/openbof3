#include <engine/base/paths/utf8.hpp>
#include <engine/client/mod_storage.hpp>

#include <algorithm>
#include <cstddef>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <iterator>
#include <vector>

namespace {

using namespace client;
using namespace core;
using namespace core;
using core::PathFromUtf8;
using sim::ModSetting;
using sim::ModStateSnapshot;

namespace fs = std::filesystem;

const byte kEmptyByte{0};

ByteSpan SpanOf(const std::vector<byte>& values) {
    if (values.empty()) return ByteSpan{&kEmptyByte, 0};
    return ByteSpan{values.data(), values.size()};
}

ModStateSnapshot SampleState() {
    ModStateSnapshot state;
    const std::vector<byte> alpha{byte{0x01}, byte{0x00}, byte{0xA5}};
    const std::vector<byte> beta{byte{0xFF}};
    state.saves.Set("alpha_mod", SpanOf(alpha));
    state.saves.Set("beta_mod", SpanOf(beta));
    state.settings = {
        ModSetting{"alpha_mod", "enabled", 1},
        ModSetting{"alpha_mod", "volume", 7},
        ModSetting{"beta_mod", "difficulty", -3},
    };
    return state;
}

Str ReadDisk(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void WriteDisk(const fs::path& path, StrView content) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

usize EntriesOnDisk(const fs::path& directory) {
    if (!fs::exists(directory)) return 0;
    return static_cast<usize>(std::distance(fs::directory_iterator(directory), fs::directory_iterator()));
}

void TestFirstRunAndRoundtrip(const fs::path& root) {
    const fs::path profile = root / "Profile Dir" / "Mods.State";
    auto store = ModProfileStore::Open(profile);
    REQUIRE(store.has_value());

    // Missing file is an empty first run; load does not create the file.
    const auto first = store->Load();
    REQUIRE(first.has_value());
    CHECK(*first == ModStateSnapshot{});
    CHECK(!fs::exists(root / "Profile Dir" / "mods.state"));

    const ModStateSnapshot state = SampleState();
    REQUIRE(store->Save(state).has_value());
    CHECK(fs::exists(root / "Profile Dir" / "mods.state"));

    const auto loaded = store->Load();
    REQUIRE(loaded.has_value());
    CHECK(*loaded == state);

    const std::vector<byte> encoded = sim::EncodeModState(state);
    const Str on_disk = ReadDisk(root / "Profile Dir" / "mods.state");
    CHECK(on_disk.size() == encoded.size());
    CHECK(std::ranges::equal(on_disk, encoded, [](char lhs, byte rhs) { return static_cast<byte>(lhs) == rhs; }));

    // Replacing an existing profile keeps only the final file and no temporary entries.
    ModStateSnapshot replacement;
    replacement.settings.push_back(ModSetting{"alpha_mod", "volume", 9});
    REQUIRE(store->Save(replacement).has_value());
    const auto replaced = store->Load();
    REQUIRE(replaced.has_value());
    CHECK(*replaced == replacement);
    CHECK(EntriesOnDisk(root / "Profile Dir") == 1u);
}

void TestCorruptFileIsNotOverwritten(const fs::path& root) {
    const fs::path profile = root / "corrupt" / "mods.state";
    auto store = ModProfileStore::Open(profile);
    REQUIRE(store.has_value());

    const Str corrupt = "MODS\xff\xff\xff\xffnot a valid profile";
    WriteDisk(profile, corrupt);

    const auto loaded = store->Load();
    REQUIRE(!loaded.has_value());
    CHECK(loaded.error() == ModProfileError::Corrupt);
    CHECK(ReadDisk(profile) == corrupt);
    CHECK(EntriesOnDisk(profile.parent_path()) == 1u);

    // An empty existing file is invalid data, not a missing first run.
    WriteDisk(profile, "");
    const auto empty_file = store->Load();
    REQUIRE(!empty_file.has_value());
    CHECK(empty_file.error() == ModProfileError::Corrupt);
    CHECK(ReadDisk(profile).empty());

    // Truncated valid encoding is corrupt too and remains untouched.
    const std::vector<byte> valid = sim::EncodeModState(SampleState());
    Str truncated(valid.size(), '\0');
    for (usize index = 0; index < valid.size(); ++index) truncated[index] = std::to_integer<char>(valid[index]);
    truncated.resize(truncated.size() - 1u);
    WriteDisk(profile, truncated);
    const auto cut = store->Load();
    REQUIRE(!cut.has_value());
    CHECK(cut.error() == ModProfileError::Corrupt);
    CHECK(ReadDisk(profile) == truncated);
}

void TestBoundsAndFailedSavePreserveOldFile(const fs::path& root) {
    const fs::path profile = root / "bounded" / "mods.state";
    auto store = ModProfileStore::Open(profile);
    REQUIRE(store.has_value());

    ModStateSnapshot small;
    small.settings.push_back(ModSetting{"mod", "opt", 1});
    REQUIRE(store->Save(small).has_value());
    const Str old_bytes = ReadDisk(profile);
    REQUIRE(!old_bytes.empty());

    // Saving a state larger than the limit fails without touching the old file.
    auto tiny = ModProfileStore::Open(profile, {.max_file_bytes = 8});
    REQUIRE(tiny.has_value());
    const auto refused = tiny->Save(SampleState());
    REQUIRE(!refused.has_value());
    CHECK(refused.error() == ModProfileError::TooLarge);
    CHECK(ReadDisk(profile) == old_bytes);

    // Loading an oversized file reports too_large and does not rewrite it.
    const auto oversized = tiny->Load();
    REQUIRE(!oversized.has_value());
    CHECK(oversized.error() == ModProfileError::TooLarge);
    CHECK(ReadDisk(profile) == old_bytes);
}

void TestInvalidProfilePath(const fs::path& root) {
    REQUIRE(!ModProfileStore::Open("").has_value());
    REQUIRE(!ModProfileStore::Open(root / "directory" / "").has_value());
    REQUIRE(!ModProfileStore::Open(root / "bad:name.state").has_value());

    const auto valid = ModProfileStore::Open(root / "plain.state");
    REQUIRE(valid.has_value());
}

void TestUtf8ProfilePath(const fs::path& root) {
    const fs::path directory = root / PathFromUtf8("Profil Ünïcode");
    const fs::path profile = directory / PathFromUtf8("Mods.État");
    auto store = ModProfileStore::Open(profile);
    REQUIRE(store.has_value());

    const ModStateSnapshot state = SampleState();
    REQUIRE(store->Save(state).has_value());
    CHECK(fs::exists(directory / PathFromUtf8("mods.État")));
    const auto loaded = store->Load();
    REQUIRE(loaded.has_value());
    CHECK(*loaded == state);
}

} // namespace

TEST_CASE("mod_storage: first run, roundtrip, atomic replace, and no implicit writes") {
    fixtures::TemporaryDirectory temporary;
    const fs::path root = temporary.Path();
    TestFirstRunAndRoundtrip(root);
    TestCorruptFileIsNotOverwritten(root);
    TestBoundsAndFailedSavePreserveOldFile(root);
    TestInvalidProfilePath(root);
    TestUtf8ProfilePath(root);
}
