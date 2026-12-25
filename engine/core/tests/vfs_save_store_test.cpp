#include <engine/core/format/format.hpp>
#include <engine/core/fs/writable_directory.hpp>
#include <engine/core/save/vfs_save_store.hpp>

#include <doctest/doctest.h>
#include <filesystem>

namespace {

struct ScopedTempDir {
    std::filesystem::path path;
    explicit ScopedTempDir(std::string_view name) {
        path = std::filesystem::temp_directory_path() / std::string(name);
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
    ~ScopedTempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

io::SaveSlotRecord MakeTestSlot(std::string id, std::string title, core::usize payload_len) {
    io::SaveSlotRecord slot;
    slot.id = std::move(id);
    slot.title = std::move(title);
    slot.updated_epoch_s = 1700000000u;
    slot.playtime_ms = 42000u;
    slot.payload.resize(payload_len);
    for (core::usize i = 0; i < payload_len; ++i) {
        slot.payload[i] = static_cast<core::byte>((i * 17u + 3u) & 0xFFu);
    }
    return slot;
}

} // namespace

TEST_CASE("io::VFSSaveStore persists slots across reloads (raw and zstd)") {
    ScopedTempDir tmp("openbof_vfs_save_store_test");
    auto dir = platform::WritableDirectory::OpenRoot(tmp.path);
    REQUIRE(dir.has_value());

    SUBCASE("uncompressed OBSV round-trip") {
        io::VFSSaveStoreOptions opts;
        opts.profile_id = "player1";
        opts.archive_path = "raw_saves.obsv";
        opts.compress_zstd = false;

        {
            io::VFSSaveStore store(*dir, opts);
            CHECK(store.ListSlotIds().empty());
            REQUIRE(store.SaveSlot(MakeTestSlot("slot-01", "Prologue", 128)).has_value());
            REQUIRE(store.SaveSlot(MakeTestSlot("slot-02", "Midgame", 256)).has_value());
            CHECK(store.ListSlotIds().size() == 2u);
        }

        io::VFSSaveStore reloaded(*dir, opts);
        CHECK(reloaded.ListSlotIds().size() == 2u);
        auto loaded = reloaded.LoadSlot("slot-02");
        REQUIRE(loaded.has_value());
        CHECK(loaded->title == "Midgame");
        CHECK(loaded->payload.size() == 256u);

        CHECK(reloaded.DeleteSlot("slot-01"));
        CHECK(reloaded.ListSlotIds().size() == 1u);
    }

    SUBCASE("zstd-compressed OBSZ round-trip") {
        io::VFSSaveStoreOptions opts;
        opts.profile_id = "player2";
        opts.archive_path = "compressed_saves.obsz";
        opts.compress_zstd = true;

        {
            io::VFSSaveStore store(*dir, opts);
            io::SaveSlotRecord big;
            big.id = "slot-zstd";
            big.title = "Compressed";
            big.payload.assign(4096u, core::byte{0x5Au});
            REQUIRE(store.SaveSlot(std::move(big)).has_value());
        }

        auto stat = (*dir)->Stat("compressed_saves.obsz");
        REQUIRE(stat.has_value());
        CHECK(stat->size < 512u);

        io::VFSSaveStore reloaded(*dir, opts);
        auto loaded = reloaded.LoadSlot("slot-zstd");
        REQUIRE(loaded.has_value());
        CHECK(loaded->title == "Compressed");
        CHECK(loaded->payload.size() == 4096u);
        CHECK(loaded->payload[0] == core::byte{0x5Au});
    }
}

TEST_CASE("core::format unified facade exposes Registry and standard codecs") {
    core::format::Registry registry;
    core::format::RegisterStandard(registry);
    CHECK(registry.HasAdapter(core::kFormatPng));
    CHECK(registry.HasAdapter(core::kFormatJson));
    CHECK(registry.HasAdapter(core::kFormatToml));
    CHECK(registry.HasAdapter(core::kFormatMarkdown));
    CHECK(registry.HasAdapter(core::kFormatZstd));

    auto parsed_json = core::format::json::ParseText(R"({"answer":42})");
    REQUIRE(parsed_json.has_value());
    REQUIRE(parsed_json->find("answer") != nullptr);
    CHECK(parsed_json->find("answer")->AsI64().value_or(0) == 42);

    auto parsed_toml = core::format::toml::ParseText("count = 7\n");
    REQUIRE(parsed_toml.has_value());
    CHECK(parsed_toml->GetI64("count").value_or(0) == 7);

    const std::array<core::byte, 8> sample = {core::byte{'a'}, core::byte{'b'}, core::byte{'c'}, core::byte{'d'},
                                              core::byte{'a'}, core::byte{'b'}, core::byte{'c'}, core::byte{'d'}};
    auto compressed = core::format::zstd::Compress(sample);
    REQUIRE(compressed.has_value());
    auto decompressed = core::format::zstd::Decompress(*compressed);
    REQUIRE(decompressed.has_value());
    CHECK(decompressed->size() == sample.size());
}
