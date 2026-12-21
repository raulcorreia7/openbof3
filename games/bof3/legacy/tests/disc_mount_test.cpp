#include <bof3/legacy/disc_mount.hpp>
#include <bof3/types.hpp>
#include <engine/core/dynlib.hpp>

#include <algorithm>
#include <cstdlib>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <string_view>

namespace {
namespace fs = std::filesystem;
using bof3::usize;
using bof3::legacy::DiscCueReader;
using bof3::legacy::make_disc_mount;
using foundation::io::vfs_error;

void write_file(const fs::path& path, std::string_view bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

std::string read_all(const foundation::io::mount& mount, std::string_view path) {
    auto source = mount.open(path);
    if (!source) return "<error>";
    std::string out(static_cast<usize>((*source)->size()), '\0');
    const auto read = (*source)->read_at(0, std::as_writable_bytes(std::span(out)));
    return read && *read == out.size() ? out : "<short>";
}
} // namespace

TEST_CASE("disc mount adapts an extracted disc folder with indexed directories") {
    const auto temp = engine::core::create_private_temp_dir();
    REQUIRE(temp);
    const fs::path root = *temp;
    std::error_code ec;
    write_file(root / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_004.22;1\n");
    write_file(root / "SLUS_004.22", "PS-X EXE");
    write_file(root / "BIN/AREA001.EMI", "field-bytes");
    write_file(root / "BIN/AREA002.EMI", "second");

    auto reader = std::make_shared<DiscCueReader>();
    const auto opened = reader->open(root.string());
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));

    auto mounted = make_disc_mount(reader);
    REQUIRE(mounted.has_value());
    const auto& mount = **mounted;

    foundation::io::vfs vfs;
    vfs.add(*mounted);
    const auto file = mount.stat("bin/area001.emi");
    const auto directory = mount.stat("bin");
    const auto alias = vfs.stat("BIN/AREA001.EMI;1");
    REQUIRE(file);
    REQUIRE(directory);
    REQUIRE(alias);
    CHECK(file->size == 11);
    CHECK(directory->directory);
    CHECK(alias->size == file->size);
    CHECK(read_all(mount, "bin/area001.emi") == "field-bytes");
    CHECK(read_all(mount, "slus_004.22") == "PS-X EXE");
    CHECK(mount.open("bin/missing.emi") == std::unexpected(vfs_error::not_found));
    CHECK(mount.stat("bin/missing.emi") == std::unexpected(vfs_error::not_found));

    const auto root_list = mount.list("");
    REQUIRE(root_list.has_value());
    CHECK(std::ranges::find(*root_list, foundation::io::dir_entry{"bin", true}) != root_list->end());
    const auto bin_list = mount.list("bin");
    REQUIRE(bin_list.has_value());
    CHECK(std::ranges::find(*bin_list, foundation::io::dir_entry{"area001.emi", false}) != bin_list->end());
    CHECK(mount.list("missing") == std::unexpected(vfs_error::not_found));

    reader.reset();
    REQUIRE(vfs.stat("bin/area002.emi"));
    CHECK(read_all(mount, "bin/area002.emi") == "second");
    CHECK(vfs.stat("bin/area002.emi")->size == 6);

    fs::remove_all(root, ec);
}

TEST_CASE("disc mount rejects a missing or unopened reader") {
    CHECK(make_disc_mount(nullptr) == std::unexpected(vfs_error::io));
    auto reader = std::make_shared<DiscCueReader>();
    CHECK(make_disc_mount(std::move(reader)) == std::unexpected(vfs_error::io));
}

TEST_CASE("disc mount reads from the real disc when available") {
    const char* source = std::getenv("BOF3_DISC");
    if (!source || !*source) return;

    auto reader = std::make_shared<DiscCueReader>();
    const auto opened = reader->open(source);
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));
    const auto entry = reader->find_file("system.cnf");
    REQUIRE(entry.has_value());

    auto mounted = make_disc_mount(reader);
    REQUIRE(mounted.has_value());
    const auto& mount = **mounted;
    REQUIRE(mount.stat("system.cnf"));
    CHECK(mount.stat("system.cnf")->size == entry->size);

    auto expected = reader->read_file("system.cnf");
    REQUIRE(expected.has_value());
    auto opened_source = mount.open("system.cnf");
    REQUIRE(opened_source.has_value());
    std::string actual(static_cast<usize>((*opened_source)->size()), '\0');
    const auto read = (*opened_source)->read_at(0, std::as_writable_bytes(std::span(actual)));
    REQUIRE(read.has_value());
    CHECK(*read == actual.size());
    CHECK(actual.size() == expected->size());
    CHECK(std::equal(actual.begin(), actual.end(), expected->begin(),
                     [](char ch, std::byte value) { return std::byte{static_cast<bof3::u8>(ch)} == value; }));
}
