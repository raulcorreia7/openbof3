#include <bof3/legacy/disc_mount.hpp>
#include <bof3/legacy/retail_adapter.hpp>
#include <bof3/types.hpp>
#include <foundation/paths/utf8.hpp>

#include "../src/streams.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <future>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace bof3;
using bof3::legacy::DiscCueReader;
using bof3::legacy::DiscSource;
using bof3::legacy::make_disc_mount;
using bof3::legacy::sectors;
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

constexpr usize kSectorBytes = 2048u;

struct SyntheticFile {
    std::string path;
    std::string bytes;
};

struct IsoNode {
    std::string name;
    bool directory = false;
    std::string bytes;
    std::vector<IsoNode> children;
    u32 lba = 0;
};

IsoNode& child_directory(IsoNode& parent, std::string_view name) {
    for (auto& child : parent.children) {
        if (child.directory && child.name == name) return child;
    }
    IsoNode created{};
    created.name = std::string(name);
    created.directory = true;
    parent.children.push_back(std::move(created));
    return parent.children.back();
}

void insert_iso_file(IsoNode& root, std::string_view path, std::string bytes) {
    const usize slash = path.find('/');
    if (slash == std::string_view::npos) {
        IsoNode file{};
        file.name = std::string(path);
        file.bytes = std::move(bytes);
        root.children.push_back(std::move(file));
        return;
    }
    insert_iso_file(child_directory(root, path.substr(0, slash)), path.substr(slash + 1), std::move(bytes));
}

u32 assign_iso_lbas(IsoNode& node, u32 next_lba) {
    for (auto& child : node.children) {
        if (child.directory) {
            child.lba = next_lba++;
            next_lba = assign_iso_lbas(child, next_lba);
        } else {
            const u32 sectors = static_cast<u32>((child.bytes.size() + kSectorBytes - 1u) / kSectorBytes);
            child.lba = sectors == 0u ? 0u : next_lba;
            next_lba += sectors;
        }
    }
    return next_lba;
}

void write_le32(std::vector<byte>& out, usize offset, u32 value) {
    out[offset] = static_cast<byte>(value & 0xFFu);
    out[offset + 1u] = static_cast<byte>((value >> 8u) & 0xFFu);
    out[offset + 2u] = static_cast<byte>((value >> 16u) & 0xFFu);
    out[offset + 3u] = static_cast<byte>((value >> 24u) & 0xFFu);
}

void write_iso_directory(std::vector<byte>& iso, const IsoNode& node) {
    usize cursor = static_cast<usize>(node.lba) * kSectorBytes;
    for (const auto& child : node.children) {
        std::string name = child.name;
        for (char& ch : name) ch = static_cast<char>(std::toupper(static_cast<u8>(ch)));
        if (!child.directory) name += ";1";
        const usize rec_len = (33u + name.size() + 1u) & ~usize{1u};
        iso[cursor] = static_cast<byte>(rec_len);
        write_le32(iso, cursor + 2u, child.lba);
        write_le32(iso, cursor + 10u,
                   child.directory ? static_cast<u32>(kSectorBytes) : static_cast<u32>(child.bytes.size()));
        iso[cursor + 25u] = child.directory ? byte{0x02} : byte{0x00};
        iso[cursor + 32u] = static_cast<byte>(name.size());
        std::memcpy(iso.data() + cursor + 33u, name.data(), name.size());
        cursor += rec_len;
        if (child.directory) {
            write_iso_directory(iso, child);
        } else if (!child.bytes.empty()) {
            std::memcpy(iso.data() + static_cast<usize>(child.lba) * kSectorBytes, child.bytes.data(),
                        child.bytes.size());
        }
    }
}

std::vector<byte> make_logical_iso(const std::vector<SyntheticFile>& files) {
    IsoNode root{};
    root.directory = true;
    root.lba = 17u;
    for (const auto& file : files) insert_iso_file(root, file.path, file.bytes);
    const u32 next = assign_iso_lbas(root, 18u);
    const u32 sectors = std::max<u32>(next, 19u);
    std::vector<byte> iso(static_cast<usize>(sectors) * kSectorBytes, byte{0});
    const usize pvd = 16u * kSectorBytes;
    iso[pvd] = byte{0x01};
    std::memcpy(iso.data() + pvd + 1u, "CD001", 5u);
    iso[pvd + 6u] = byte{0x01};
    write_le32(iso, pvd + 156u + 2u, 17u);
    write_le32(iso, pvd + 156u + 10u, static_cast<u32>(kSectorBytes));
    write_iso_directory(iso, root);
    return iso;
}

enum class IsoLayout : u8 { Cooked2048, Mode2_2352, Mode2_2336 };

std::vector<byte> wrap_iso(const std::vector<byte>& logical, IsoLayout layout) {
    if (layout == IsoLayout::Cooked2048) return logical;
    constexpr std::array<byte, 12> kSync = {byte{0x00}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
                                            byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x00}};
    constexpr std::array<byte, 8> kSubheader = {byte{0x00}, byte{0x00}, byte{0x08}, byte{0x01},
                                                byte{0x00}, byte{0x00}, byte{0x08}, byte{0x01}};
    const u32 stride = layout == IsoLayout::Mode2_2352 ? 2352u : 2336u;
    const u32 data_offset = layout == IsoLayout::Mode2_2352 ? 24u : 8u;
    const usize sectors = logical.size() / kSectorBytes;
    std::vector<byte> out(static_cast<usize>(sectors) * stride, byte{0});
    for (usize i = 0; i < sectors; ++i) {
        byte* dest = out.data() + i * stride;
        if (layout == IsoLayout::Mode2_2352) std::memcpy(dest, kSync.data(), kSync.size());
        std::memcpy(dest + data_offset - 8u, kSubheader.data(), kSubheader.size());
        std::memcpy(dest + data_offset, logical.data() + i * kSectorBytes, kSectorBytes);
    }
    return out;
}

void write_bytes(const fs::path& path, const std::vector<byte>& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    if (!bytes.empty()) {
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
}

std::string as_string(const std::vector<byte>& bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::vector<byte> as_bytes(std::string_view text) {
    std::vector<byte> out(text.size());
    std::memcpy(out.data(), text.data(), text.size());
    return out;
}
} // namespace

TEST_CASE("disc mount adapts an extracted disc folder with indexed directories") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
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
                     [](char ch, std::byte value) { return std::byte{static_cast<u8>(ch)} == value; }));
}

TEST_CASE("disc source prefers an extracted folder over malformed or ambiguous cues") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
    write_file(root / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_004.22;1\n");
    write_file(root / "SLUS_004.22", "PS-X EXE");
    write_file(root / "BIN/AREA001.EMI", "host-bytes");
    write_file(root / "broken.cue", "not a cue file\n");
    write_file(root / "missing.cue", "FILE \"gone.bin\" BINARY\n  TRACK 01 MODE2/2352\n");

    DiscSource source;
    const auto opened = source.open(root.string());
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));
    CHECK(source.is_directory());
    CHECK_FALSE(source.has_image());
    const auto entry = source.find_file("bin/area001.emi");
    REQUIRE(entry.has_value());
    const auto bytes = source.read_file("bin/area001.emi");
    REQUIRE(bytes.has_value());
    CHECK(as_string(*bytes) == "host-bytes");

    DiscCueReader compatible;
    CHECK(compatible.open(root.string()).has_value());

    fs::remove(root / "broken.cue");
    fs::remove(root / "missing.cue");
    write_bytes(root / "data.img", make_logical_iso({{"BIN/AREA001.EMI", "ignored"}, {"BIN/OTHER.EMI", "from-image"}}));
    REQUIRE(source.open(root.string()));
    CHECK(source.is_directory());
    CHECK(source.has_image());
    CHECK(source.read_file("bin/area001.emi") == as_bytes("host-bytes"));
    CHECK(source.read_file("bin/other.emi") == as_bytes("from-image"));
}

TEST_CASE("disc source overlays a partial folder on an image and delegates misses") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
    write_bytes(root / "disc.iso", make_logical_iso({{"SYSTEM.CNF", "image-cnf"},
                                                     {"SLUS_004.22", "PS-X EXE"},
                                                     {"BIN/FROM_IMAGE.EMI", "image-data"},
                                                     {"BIN/OVERRIDE.EMI", "image-override"}}));
    write_file(root / "SYSTEM.CNF", "host-cnf");
    write_file(root / "BIN/OVERRIDE.EMI", "host-override-bytes");

    DiscSource source;
    const auto opened = source.open(root.string());
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));
    CHECK(source.has_image());
    CHECK(source.has_host_files());
    CHECK(source.host_path("system.cnf").has_value());
    CHECK_FALSE(source.host_path("slus_004.22").has_value());
    const auto cnf = source.read_file("system.cnf");
    REQUIRE(cnf.has_value());
    CHECK(as_string(*cnf) == "host-cnf");
    const auto slus = source.read_file("slus_004.22");
    REQUIRE(slus.has_value());
    CHECK(as_string(*slus) == "PS-X EXE");
    const auto override_file = source.read_file("bin/override.emi");
    REQUIRE(override_file.has_value());
    CHECK(as_string(*override_file) == "host-override-bytes");
    const auto image_file = source.read_file("bin/from_image.emi");
    REQUIRE(image_file.has_value());
    CHECK(as_string(*image_file) == "image-data");
    const auto override_entry = source.find_file("bin/override.emi");
    REQUIRE(override_entry.has_value());
    CHECK(override_entry->size == 19u);

    DiscSource via_bin;
    const auto bin_opened = via_bin.open((root / "BIN").string());
    REQUIRE_MESSAGE(bin_opened.has_value(), (bin_opened ? "" : bin_opened.error().c_str()));
    const auto delegated = via_bin.read_file("bin/from_image.emi");
    REQUIRE(delegated.has_value());
    CHECK(as_string(*delegated) == "image-data");
    const auto overridden = via_bin.read_file("bin/override.emi");
    REQUIRE(overridden.has_value());
    CHECK(as_string(*overridden) == "host-override-bytes");
}

TEST_CASE("disc source rejects ambiguous image fallbacks but accepts cue and track pairs") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
    const auto iso = make_logical_iso({{"HELLO.TXT", "hello world"}});

    const fs::path cue_dir = root / "cue_pair";
    write_bytes(cue_dir / "track.bin", iso);
    write_file(cue_dir / "game.cue", "FILE \"track.bin\" BINARY\n  TRACK 01 MODE2/2352\n");
    DiscSource cue_source;
    const auto cue_opened = cue_source.open(cue_dir.string());
    REQUIRE_MESSAGE(cue_opened.has_value(), (cue_opened ? "" : cue_opened.error().c_str()));
    const auto cue_hello = cue_source.read_file("hello.txt");
    REQUIRE(cue_hello.has_value());
    CHECK(as_string(*cue_hello) == "hello world");

    const fs::path multi_dir = root / "multi_image";
    write_bytes(multi_dir / "a.iso", iso);
    write_bytes(multi_dir / "b.iso", iso);
    DiscSource multi;
    const auto multi_result = multi.open(multi_dir.string());
    CHECK_FALSE(multi_result.has_value());
    if (!multi_result) CHECK(multi_result.error().find("multiple") != std::string::npos);

    const fs::path mixed_dir = root / "cue_plus_iso";
    write_bytes(mixed_dir / "track.bin", iso);
    write_bytes(mixed_dir / "extra.iso", iso);
    write_file(mixed_dir / "game.cue", "FILE \"track.bin\" BINARY\n");
    DiscSource mixed;
    const auto mixed_result = mixed.open(mixed_dir.string());
    CHECK_FALSE(mixed_result.has_value());
    if (!mixed_result) CHECK(mixed_result.error().find("multiple") != std::string::npos);
}

TEST_CASE("disc source keeps the anchored image open across host replacement") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
    write_bytes(root / "disc.iso", make_logical_iso({{"HELLO.TXT", "hello world"}}));

    DiscSource source;
    const auto opened = source.open((root / "disc.iso").string());
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));
    std::error_code ec;
    fs::rename(root / "disc.iso", root / "moved.iso", ec);
    REQUIRE_FALSE(ec);
    write_bytes(root / "disc.iso", make_logical_iso({{"HELLO.TXT", "replacement"}}));

    const auto bytes = source.read_file("hello.txt");
    REQUIRE(bytes.has_value());
    CHECK(as_string(*bytes) == "hello world");
    const auto prefix = source.read_file_prefix("hello.txt", 5u);
    REQUIRE(prefix.has_value());
    CHECK(as_string(*prefix) == "hello");

    std::array<byte, 5> identity{};
    REQUIRE(source.read_image(16u * kSectorBytes + 1u, identity).has_value());
    CHECK(std::memcmp(identity.data(), "CD001", 5u) == 0);
}

TEST_CASE("disc source preserves 2048/2352/2336 layouts and XA sector iteration") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
    std::string str_logical;
    str_logical.append("XA-SECTOR-0", 11u);
    str_logical.resize(kSectorBytes, '\x11');
    const usize second = str_logical.size();
    str_logical.append("XA-SECTOR-1", 11u);
    str_logical.resize(2u * kSectorBytes, '\x22');

    struct LayoutCase {
        IsoLayout layout;
        const char* filename;
        u32 stride;
        u32 offset;
    };
    constexpr LayoutCase layouts[] = {{IsoLayout::Cooked2048, "layout_2048.iso", 2048, 0},
                                      {IsoLayout::Mode2_2352, "layout_2352.bin", 2352, 24},
                                      {IsoLayout::Mode2_2336, "layout_2336.bin", 2336, 8}};
    for (const auto& [layout, filename, stride, data_offset] : layouts) {
        const auto iso = make_logical_iso({{"HELLO.TXT", "hello world"}, {"BIN/TEST.STR", str_logical}});
        const fs::path image_path = root / filename;
        write_bytes(image_path, wrap_iso(iso, layout));

        DiscSource source;
        const auto opened = source.open(image_path.string());
        REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));
        CHECK(source.sector_size() == stride);
        CHECK(source.sector_data_offset() == data_offset);
        CHECK(source.has_raw_xa_sectors() == (layout != IsoLayout::Cooked2048));

        const auto hello = source.read_file("hello.txt");
        REQUIRE(hello.has_value());
        CHECK(as_string(*hello) == "hello world");
        const auto prefix = source.read_file_prefix("hello.txt", 5u);
        REQUIRE(prefix.has_value());
        CHECK(as_string(*prefix) == "hello");

        const auto entry = source.find_file("bin/test.str");
        REQUIRE(entry.has_value());
        usize visits = 0;
        sectors(source, *entry, [&](ByteSpan raw) {
            REQUIRE(raw.size() == 2336u);
            const usize base = visits == 0 ? 0u : second;
            CHECK(std::memcmp(raw.data() + 8u, str_logical.data() + base, 11u) == 0);
            ++visits;
        });
        CHECK(visits == (layout == IsoLayout::Cooked2048 ? 0u : 2u));
    }

    const std::array<std::pair<IsoLayout, const char*>, 2> host_layouts = {{
        {IsoLayout::Mode2_2352, "host_2352"},
        {IsoLayout::Mode2_2336, "host_2336"},
    }};
    for (const auto& [layout, name] : host_layouts) {
        const fs::path folder = root / name;
        write_file(folder / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_004.22;1\n");
        write_file(folder / "SLUS_004.22", "PS-X EXE");
        write_bytes(folder / "BIN/TEST.STR", wrap_iso(as_bytes(str_logical), layout));

        DiscSource source;
        const auto opened = source.open(folder.string());
        REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));
        CHECK(source.is_directory());
        const auto entry = source.find_file("bin/test.str");
        REQUIRE(entry.has_value());
        CHECK(entry->size == 2u * kSectorBytes);
        usize visits = 0;
        sectors(source, *entry, [&](ByteSpan raw) {
            REQUIRE(raw.size() == 2336u);
            const usize base = visits == 0 ? 0u : second;
            CHECK(std::memcmp(raw.data() + 8u, str_logical.data() + base, 11u) == 0);
            ++visits;
        });
        CHECK(visits == 2u);
    }
}

TEST_CASE("disc views outlive the reader and read unaligned ranges over sector boundaries") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
    const auto folder = root / u8"東京 - Café";
    std::string contents(kSectorBytes - 2, 'x');
    contents += "payload";
    for (const auto layout : {IsoLayout::Cooked2048, IsoLayout::Mode2_2336, IsoLayout::Mode2_2352}) {
        write_bytes(folder / "DATA.BIN", wrap_iso(make_logical_iso({{"BIN/TEST.EMI", contents}}), layout));
        write_file(folder / "read.CUE", "FILE \"data.bin\" BINARY\n  TRACK 01 MODE2/2352\n");
        auto source = std::make_shared<DiscSource>();
        REQUIRE(source->open(foundation::paths::path_to_utf8(folder / "read.CUE")));
        auto mount = make_disc_mount(source);
        REQUIRE(mount);
        auto view = (*mount)->open("bin/test.emi");
        REQUIRE(view);
        CHECK(source->cache_stats().entries == 0);
        mount->reset();
        source.reset();
        std::array<byte, 12> out{};
        CHECK((*view)->size() == contents.size());
        REQUIRE((*view)->read_at(kSectorBytes - 2, out) == 7);
        CHECK(std::memcmp(out.data(), "payload", 7) == 0);
        CHECK(out[7] == byte{0});
        CHECK((*view)->read_at(contents.size(), out) == 0);
        CHECK((*view)->read_at(contents.size() + 1, out) == std::unexpected(foundation::io::read_error::out_of_range));
    }
}

TEST_CASE("disc index rejects invalid extents, recursive directories and malformed names before replacing the reader") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
    const auto valid = make_logical_iso({{"BIN/HELLO.TXT", "intact"}});
    write_bytes(root / "ok.iso", valid);
    DiscSource source;
    REQUIRE(source.open((root / "ok.iso").string()));
    for (unsigned corruption = 0; corruption < 4; ++corruption) {
        auto image = valid;
        constexpr usize directory = 17 * kSectorBytes;
        switch (corruption) {
        case 0:
            write_le32(image, directory + 2, 17);
            break;
        case 1:
            write_le32(image, directory + 10, 0xffffffffu);
            break;
        case 2:
            image[directory + 32] = byte{255};
            break;
        default:
            write_le32(image, 18 * kSectorBytes + 2, 100);
            break;
        }
        write_bytes(root / "bad.iso", image);
        CHECK_FALSE(source.open((root / "bad.iso").string()));
        CHECK(source.read_file("bin/hello.txt") == as_bytes("intact"));
    }
}

TEST_CASE("disc mounts and queued reads retain the selected image across reopen") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
    write_bytes(root / "first.iso", make_logical_iso({{"PAYLOAD", "before"}}));
    write_bytes(root / "second.iso", make_logical_iso({{"PAYLOAD", "after"}}));
    auto reader = std::make_shared<DiscSource>();
    reader->set_cache_budget(3, 128);
    REQUIRE(reader->open((root / "first.iso").string()));
    const auto mounted = make_disc_mount(reader);
    REQUIRE(mounted);
    engine::core::JobSystem jobs(1);
    std::promise<void> release;
    std::promise<std::string> result;
    auto ready = release.get_future().share();
    jobs.submit_async([ready](u32) { ready.wait(); });
    reader->read_file_async("payload", jobs,
                            [&](const auto& bytes) { result.set_value(bytes ? as_string(*bytes) : ""); });
    const auto reopened = reader->open((root / "second.iso").string());
    release.set_value();
    REQUIRE(reopened);
    CHECK(result.get_future().get() == "before");
    CHECK(read_all(**mounted, "payload") == "before");
    CHECK(reader->read_file("payload") == as_bytes("after"));
    CHECK(reader->cache_stats().max_entries == 3);
    CHECK(reader->cache_stats().max_bytes == 128);
}
