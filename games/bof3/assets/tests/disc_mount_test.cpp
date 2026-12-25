#include <bof3/assets/import/disc_mount.hpp>
#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/assets/import/streams.hpp>
#include <bof3/assets/schema/types.hpp>
#include <engine/core/utf8.hpp>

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
using bof3::assets::import::DiscCueReader;
using bof3::assets::import::DiscSource;
using bof3::assets::import::MakeDiscMount;
using bof3::assets::import::Sectors;
using io::VfsError;

void WriteFile(const fs::path& path, std::string_view bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

std::string ReadAll(const io::Mount& mount, std::string_view path) {
    auto source = mount.Open(path);
    if (!source) return "<error>";
    std::string out(static_cast<usize>((*source)->size()), '\0');
    const auto read = (*source)->ReadAt(0, std::as_writable_bytes(std::span(out)));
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

IsoNode& ChildDirectory(IsoNode& parent, std::string_view name) {
    for (auto& child : parent.children) {
        if (child.directory && child.name == name) return child;
    }
    IsoNode created{};
    created.name = std::string(name);
    created.directory = true;
    parent.children.push_back(std::move(created));
    return parent.children.back();
}

void InsertIsoFile(IsoNode& root, std::string_view path, std::string bytes) {
    const usize slash = path.find('/');
    if (slash == std::string_view::npos) {
        IsoNode file{};
        file.name = std::string(path);
        file.bytes = std::move(bytes);
        root.children.push_back(std::move(file));
        return;
    }
    InsertIsoFile(ChildDirectory(root, path.substr(0, slash)), path.substr(slash + 1), std::move(bytes));
}

u32 AssignIsoLbas(IsoNode& node, u32 next_lba) {
    for (auto& child : node.children) {
        if (child.directory) {
            child.lba = next_lba++;
            next_lba = AssignIsoLbas(child, next_lba);
        } else {
            const u32 sectors = static_cast<u32>((child.bytes.size() + kSectorBytes - 1u) / kSectorBytes);
            child.lba = sectors == 0u ? 0u : next_lba;
            next_lba += sectors;
        }
    }
    return next_lba;
}

void WriteLe32(std::vector<byte>& out, usize offset, u32 value) {
    out[offset] = static_cast<byte>(value & 0xFFu);
    out[offset + 1u] = static_cast<byte>((value >> 8u) & 0xFFu);
    out[offset + 2u] = static_cast<byte>((value >> 16u) & 0xFFu);
    out[offset + 3u] = static_cast<byte>((value >> 24u) & 0xFFu);
}

void WriteIsoDirectory(std::vector<byte>& iso, const IsoNode& node) {
    usize cursor = static_cast<usize>(node.lba) * kSectorBytes;
    for (const auto& child : node.children) {
        std::string name = child.name;
        for (char& ch : name) ch = static_cast<char>(std::toupper(static_cast<u8>(ch)));
        if (!child.directory) name += ";1";
        const usize rec_len = (33u + name.size() + 1u) & ~usize{1u};
        iso[cursor] = static_cast<byte>(rec_len);
        WriteLe32(iso, cursor + 2u, child.lba);
        WriteLe32(iso, cursor + 10u,
                  child.directory ? static_cast<u32>(kSectorBytes) : static_cast<u32>(child.bytes.size()));
        iso[cursor + 25u] = child.directory ? byte{0x02} : byte{0x00};
        iso[cursor + 32u] = static_cast<byte>(name.size());
        std::memcpy(iso.data() + cursor + 33u, name.data(), name.size());
        cursor += rec_len;
        if (child.directory) {
            WriteIsoDirectory(iso, child);
        } else if (!child.bytes.empty()) {
            std::memcpy(iso.data() + static_cast<usize>(child.lba) * kSectorBytes, child.bytes.data(),
                        child.bytes.size());
        }
    }
}

std::vector<byte> MakeLogicalIso(const std::vector<SyntheticFile>& files) {
    IsoNode root{};
    root.directory = true;
    root.lba = 17u;
    for (const auto& file : files) InsertIsoFile(root, file.path, file.bytes);
    const u32 next = AssignIsoLbas(root, 18u);
    const u32 sectors = std::max<u32>(next, 19u);
    std::vector<byte> iso(static_cast<usize>(sectors) * kSectorBytes, byte{0});
    const usize pvd = 16u * kSectorBytes;
    iso[pvd] = byte{0x01};
    std::memcpy(iso.data() + pvd + 1u, "CD001", 5u);
    iso[pvd + 6u] = byte{0x01};
    WriteLe32(iso, pvd + 156u + 2u, 17u);
    WriteLe32(iso, pvd + 156u + 10u, static_cast<u32>(kSectorBytes));
    WriteIsoDirectory(iso, root);
    return iso;
}

enum class IsoLayout : u8 { Cooked2048, Mode22352, Mode22336 };

std::vector<byte> WrapIso(const std::vector<byte>& logical, IsoLayout layout) {
    if (layout == IsoLayout::Cooked2048) return logical;
    constexpr std::array<byte, 12> kSync = {byte{0x00}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
                                            byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x00}};
    constexpr std::array<byte, 8> kSubheader = {byte{0x00}, byte{0x00}, byte{0x08}, byte{0x01},
                                                byte{0x00}, byte{0x00}, byte{0x08}, byte{0x01}};
    const u32 stride = layout == IsoLayout::Mode22352 ? 2352u : 2336u;
    const u32 data_offset = layout == IsoLayout::Mode22352 ? 24u : 8u;
    const usize sectors = logical.size() / kSectorBytes;
    std::vector<byte> out(static_cast<usize>(sectors) * stride, byte{0});
    for (usize i = 0; i < sectors; ++i) {
        byte* dest = out.data() + i * stride;
        if (layout == IsoLayout::Mode22352) std::memcpy(dest, kSync.data(), kSync.size());
        std::memcpy(dest + data_offset - 8u, kSubheader.data(), kSubheader.size());
        std::memcpy(dest + data_offset, logical.data() + i * kSectorBytes, kSectorBytes);
    }
    return out;
}

void WriteBytes(const fs::path& path, const std::vector<byte>& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    if (!bytes.empty()) {
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
}

std::string AsString(const std::vector<byte>& bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::vector<byte> AsBytes(std::string_view text) {
    std::vector<byte> out(text.size());
    std::memcpy(out.data(), text.data(), text.size());
    return out;
}
} // namespace

TEST_CASE("disc mount adapts an extracted disc folder with indexed directories") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    WriteFile(root / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_004.22;1\n");
    WriteFile(root / "SLUS_004.22", "PS-X EXE");
    WriteFile(root / "BIN/AREA001.EMI", "field-bytes");
    WriteFile(root / "BIN/AREA002.EMI", "second");

    auto reader = std::make_shared<DiscCueReader>();
    const auto opened = reader->Open(root.string());
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));

    auto mounted = MakeDiscMount(reader);
    REQUIRE(mounted.has_value());
    const auto& mount = **mounted;

    io::Vfs vfs;
    vfs.Add(*mounted);
    const auto file = mount.Stat("bin/area001.emi");
    const auto directory = mount.Stat("bin");
    const auto alias = vfs.Stat("BIN/AREA001.EMI;1");
    REQUIRE(file);
    REQUIRE(directory);
    REQUIRE(alias);
    CHECK(file->size == 11);
    CHECK(directory->directory);
    CHECK(alias->size == file->size);
    CHECK(ReadAll(mount, "bin/area001.emi") == "field-bytes");
    CHECK(ReadAll(mount, "slus_004.22") == "PS-X EXE");
    CHECK(mount.Open("bin/missing.emi") == std::unexpected(VfsError::NotFound));
    CHECK(mount.Stat("bin/missing.emi") == std::unexpected(VfsError::NotFound));

    const auto root_list = mount.List("");
    REQUIRE(root_list.has_value());
    CHECK(std::ranges::find(*root_list, io::DirEntry{"bin", true}) != root_list->end());
    const auto bin_list = mount.List("bin");
    REQUIRE(bin_list.has_value());
    CHECK(std::ranges::find(*bin_list, io::DirEntry{"area001.emi", false}) != bin_list->end());
    CHECK(mount.List("missing") == std::unexpected(VfsError::NotFound));

    reader.reset();
    REQUIRE(vfs.Stat("bin/area002.emi"));
    CHECK(ReadAll(mount, "bin/area002.emi") == "second");
    CHECK(vfs.Stat("bin/area002.emi")->size == 6);
}

TEST_CASE("disc mount rejects a missing or unopened reader") {
    CHECK(MakeDiscMount(nullptr) == std::unexpected(VfsError::Io));
    auto reader = std::make_shared<DiscCueReader>();
    CHECK(MakeDiscMount(std::move(reader)) == std::unexpected(VfsError::Io));
}

TEST_CASE("disc mount reads from the real disc when available") {
    const char* source = std::getenv("BOF3_DISC");
    if (!source || !*source) return;

    auto reader = std::make_shared<DiscCueReader>();
    const auto opened = reader->Open(source);
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));
    const auto entry = reader->FindFile("system.cnf");
    REQUIRE(entry.has_value());

    auto mounted = MakeDiscMount(reader);
    REQUIRE(mounted.has_value());
    const auto& mount = **mounted;
    REQUIRE(mount.Stat("system.cnf"));
    CHECK(mount.Stat("system.cnf")->size == entry->size);

    auto expected = reader->ReadFile("system.cnf");
    REQUIRE(expected.has_value());
    auto opened_source = mount.Open("system.cnf");
    REQUIRE(opened_source.has_value());
    std::string actual(static_cast<usize>((*opened_source)->size()), '\0');
    const auto read = (*opened_source)->ReadAt(0, std::as_writable_bytes(std::span(actual)));
    REQUIRE(read.has_value());
    CHECK(*read == actual.size());
    CHECK(actual.size() == expected->size());
    CHECK(std::equal(actual.begin(), actual.end(), expected->begin(),
                     [](char ch, std::byte value) { return std::byte{static_cast<u8>(ch)} == value; }));
}

TEST_CASE("disc source prefers an extracted folder over malformed or ambiguous cues") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    WriteFile(root / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_004.22;1\n");
    WriteFile(root / "SLUS_004.22", "PS-X EXE");
    WriteFile(root / "BIN/AREA001.EMI", "host-bytes");
    WriteFile(root / "broken.cue", "not a cue file\n");
    WriteFile(root / "missing.cue", "FILE \"gone.bin\" BINARY\n  TRACK 01 MODE2/2352\n");

    DiscSource source;
    const auto opened = source.Open(root.string());
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));
    CHECK(source.IsDirectory());
    CHECK_FALSE(source.HasImage());
    const auto entry = source.FindFile("bin/area001.emi");
    REQUIRE(entry.has_value());
    const auto bytes = source.ReadFile("bin/area001.emi");
    REQUIRE(bytes.has_value());
    CHECK(AsString(*bytes) == "host-bytes");

    DiscCueReader compatible;
    CHECK(compatible.Open(root.string()).has_value());

    fs::remove(root / "broken.cue");
    fs::remove(root / "missing.cue");
    WriteBytes(root / "data.img", MakeLogicalIso({{"BIN/AREA001.EMI", "ignored"}, {"BIN/OTHER.EMI", "from-image"}}));
    REQUIRE(source.Open(root.string()));
    CHECK(source.IsDirectory());
    CHECK(source.HasImage());
    CHECK(source.ReadFile("bin/area001.emi") == AsBytes("host-bytes"));
    CHECK(source.ReadFile("bin/other.emi") == AsBytes("from-image"));
}

TEST_CASE("disc source overlays a partial folder on an image and delegates misses") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    WriteBytes(root / "disc.iso", MakeLogicalIso({{"SYSTEM.CNF", "image-cnf"},
                                                  {"SLUS_004.22", "PS-X EXE"},
                                                  {"BIN/FROM_IMAGE.EMI", "image-data"},
                                                  {"BIN/OVERRIDE.EMI", "image-override"}}));
    WriteFile(root / "SYSTEM.CNF", "host-cnf");
    WriteFile(root / "BIN/OVERRIDE.EMI", "host-override-bytes");

    DiscSource source;
    const auto opened = source.Open(root.string());
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));
    CHECK(source.HasImage());
    CHECK(source.HasHostFiles());
    CHECK(source.HostPath("system.cnf").has_value());
    CHECK_FALSE(source.HostPath("slus_004.22").has_value());
    const auto cnf = source.ReadFile("system.cnf");
    REQUIRE(cnf.has_value());
    CHECK(AsString(*cnf) == "host-cnf");
    const auto slus = source.ReadFile("slus_004.22");
    REQUIRE(slus.has_value());
    CHECK(AsString(*slus) == "PS-X EXE");
    const auto override_file = source.ReadFile("bin/override.emi");
    REQUIRE(override_file.has_value());
    CHECK(AsString(*override_file) == "host-override-bytes");
    const auto image_file = source.ReadFile("bin/from_image.emi");
    REQUIRE(image_file.has_value());
    CHECK(AsString(*image_file) == "image-data");
    const auto override_entry = source.FindFile("bin/override.emi");
    REQUIRE(override_entry.has_value());
    CHECK(override_entry->size == 19u);

    DiscSource via_bin;
    const auto bin_opened = via_bin.Open((root / "BIN").string());
    REQUIRE_MESSAGE(bin_opened.has_value(), (bin_opened ? "" : bin_opened.error().c_str()));
    const auto delegated = via_bin.ReadFile("bin/from_image.emi");
    REQUIRE(delegated.has_value());
    CHECK(AsString(*delegated) == "image-data");
    const auto overridden = via_bin.ReadFile("bin/override.emi");
    REQUIRE(overridden.has_value());
    CHECK(AsString(*overridden) == "host-override-bytes");
}

TEST_CASE("disc source rejects ambiguous image fallbacks but accepts cue and track pairs") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    const auto iso = MakeLogicalIso({{"HELLO.TXT", "hello world"}});

    const fs::path cue_dir = root / "cue_pair";
    WriteBytes(cue_dir / "track.bin", iso);
    WriteFile(cue_dir / "game.cue", "FILE \"track.bin\" BINARY\n  TRACK 01 MODE2/2352\n");
    DiscSource cue_source;
    const auto cue_opened = cue_source.Open(cue_dir.string());
    REQUIRE_MESSAGE(cue_opened.has_value(), (cue_opened ? "" : cue_opened.error().c_str()));
    const auto cue_hello = cue_source.ReadFile("hello.txt");
    REQUIRE(cue_hello.has_value());
    CHECK(AsString(*cue_hello) == "hello world");

    const fs::path multi_dir = root / "multi_image";
    WriteBytes(multi_dir / "a.iso", iso);
    WriteBytes(multi_dir / "b.iso", iso);
    DiscSource multi;
    const auto multi_result = multi.Open(multi_dir.string());
    CHECK_FALSE(multi_result.has_value());
    if (!multi_result) CHECK(multi_result.error().find("multiple") != std::string::npos);

    const fs::path mixed_dir = root / "cue_plus_iso";
    WriteBytes(mixed_dir / "track.bin", iso);
    WriteBytes(mixed_dir / "extra.iso", iso);
    WriteFile(mixed_dir / "game.cue", "FILE \"track.bin\" BINARY\n");
    DiscSource mixed;
    const auto mixed_result = mixed.Open(mixed_dir.string());
    CHECK_FALSE(mixed_result.has_value());
    if (!mixed_result) CHECK(mixed_result.error().find("multiple") != std::string::npos);
}

TEST_CASE("disc source keeps the anchored image open across host replacement") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    WriteBytes(root / "disc.iso", MakeLogicalIso({{"HELLO.TXT", "hello world"}}));

    DiscSource source;
    const auto opened = source.Open((root / "disc.iso").string());
    REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));
    std::error_code ec;
    fs::rename(root / "disc.iso", root / "moved.iso", ec);
    REQUIRE_FALSE(ec);
    WriteBytes(root / "disc.iso", MakeLogicalIso({{"HELLO.TXT", "replacement"}}));

    const auto bytes = source.ReadFile("hello.txt");
    REQUIRE(bytes.has_value());
    CHECK(AsString(*bytes) == "hello world");
    const auto prefix = source.ReadFilePrefix("hello.txt", 5u);
    REQUIRE(prefix.has_value());
    CHECK(AsString(*prefix) == "hello");

    std::array<byte, 5> identity{};
    REQUIRE(source.ReadImage(16u * kSectorBytes + 1u, identity).has_value());
    CHECK(std::memcmp(identity.data(), "CD001", 5u) == 0);
}

TEST_CASE("disc source preserves 2048/2352/2336 layouts and XA sector iteration") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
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
    constexpr LayoutCase kLayouts[] = {{IsoLayout::Cooked2048, "layout_2048.iso", 2048, 0},
                                       {IsoLayout::Mode22352, "layout_2352.bin", 2352, 24},
                                       {IsoLayout::Mode22336, "layout_2336.bin", 2336, 8}};
    for (const auto& [layout, filename, stride, data_offset] : kLayouts) {
        const auto iso = MakeLogicalIso({{"HELLO.TXT", "hello world"}, {"BIN/TEST.STR", str_logical}});
        const fs::path image_path = root / filename;
        WriteBytes(image_path, WrapIso(iso, layout));

        DiscSource source;
        const auto opened = source.Open(image_path.string());
        REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));
        CHECK(source.SectorSize() == stride);
        CHECK(source.SectorDataOffset() == data_offset);
        CHECK(source.HasRawXaSectors() == (layout != IsoLayout::Cooked2048));

        const auto hello = source.ReadFile("hello.txt");
        REQUIRE(hello.has_value());
        CHECK(AsString(*hello) == "hello world");
        const auto prefix = source.ReadFilePrefix("hello.txt", 5u);
        REQUIRE(prefix.has_value());
        CHECK(AsString(*prefix) == "hello");

        const auto entry = source.FindFile("bin/test.str");
        REQUIRE(entry.has_value());
        usize visits = 0;
        Sectors(source, *entry, [&](ByteSpan raw) {
            REQUIRE(raw.size() == 2336u);
            const usize base = visits == 0 ? 0u : second;
            CHECK(std::memcmp(raw.data() + 8u, str_logical.data() + base, 11u) == 0);
            ++visits;
        });
        CHECK(visits == (layout == IsoLayout::Cooked2048 ? 0u : 2u));
    }

    const std::array<std::pair<IsoLayout, const char*>, 2> host_layouts = {{
        {IsoLayout::Mode22352, "host_2352"},
        {IsoLayout::Mode22336, "host_2336"},
    }};
    for (const auto& [layout, name] : host_layouts) {
        const fs::path folder = root / name;
        WriteFile(folder / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_004.22;1\n");
        WriteFile(folder / "SLUS_004.22", "PS-X EXE");
        WriteBytes(folder / "BIN/TEST.STR", WrapIso(AsBytes(str_logical), layout));

        DiscSource source;
        const auto opened = source.Open(folder.string());
        REQUIRE_MESSAGE(opened.has_value(), (opened ? "" : opened.error().c_str()));
        CHECK(source.IsDirectory());
        const auto entry = source.FindFile("bin/test.str");
        REQUIRE(entry.has_value());
        CHECK(entry->size == 2u * kSectorBytes);
        usize visits = 0;
        Sectors(source, *entry, [&](ByteSpan raw) {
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
    const auto root = temporary.Path();
    const auto folder = root / u8"東京 - Café";
    std::string contents(kSectorBytes - 2, 'x');
    contents += "payload";
    for (const auto layout : {IsoLayout::Cooked2048, IsoLayout::Mode22336, IsoLayout::Mode22352}) {
        WriteBytes(folder / "DATA.BIN", WrapIso(MakeLogicalIso({{"BIN/TEST.EMI", contents}}), layout));
        WriteFile(folder / "read.CUE", "FILE \"data.bin\" BINARY\n  TRACK 01 MODE2/2352\n");
        auto source = std::make_shared<DiscSource>();
        REQUIRE(source->Open(core::PathToUtf8(folder / "read.CUE")));
        auto mount = MakeDiscMount(source);
        REQUIRE(mount);
        auto view = (*mount)->Open("bin/test.emi");
        REQUIRE(view);
        CHECK(source->CacheStats().entries == 0);
        mount->reset();
        source.reset();
        std::array<byte, 12> out{};
        CHECK((*view)->size() == contents.size());
        REQUIRE((*view)->ReadAt(kSectorBytes - 2, out) == 7);
        CHECK(std::memcmp(out.data(), "payload", 7) == 0);
        CHECK(out[7] == byte{0});
        CHECK((*view)->ReadAt(contents.size(), out) == 0);
        CHECK((*view)->ReadAt(contents.size() + 1, out) == std::unexpected(io::ReadError::OutOfRange));
    }
}

TEST_CASE("disc index rejects invalid extents, recursive directories and malformed names before replacing the reader") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    const auto valid = MakeLogicalIso({{"BIN/HELLO.TXT", "intact"}});
    WriteBytes(root / "ok.iso", valid);
    DiscSource source;
    REQUIRE(source.Open((root / "ok.iso").string()));
    for (unsigned corruption = 0; corruption < 4; ++corruption) {
        auto image = valid;
        constexpr usize kDirectory = 17 * kSectorBytes;
        switch (corruption) {
        case 0:
            WriteLe32(image, kDirectory + 2, 17);
            break;
        case 1:
            WriteLe32(image, kDirectory + 10, 0xffffffffu);
            break;
        case 2:
            image[kDirectory + 32] = byte{255};
            break;
        default:
            WriteLe32(image, 18 * kSectorBytes + 2, 100);
            break;
        }
        WriteBytes(root / "bad.iso", image);
        CHECK_FALSE(source.Open((root / "bad.iso").string()));
        CHECK(source.ReadFile("bin/hello.txt") == AsBytes("intact"));
    }
}

TEST_CASE("disc mounts and queued reads retain the selected image across reopen") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    WriteBytes(root / "first.iso", MakeLogicalIso({{"PAYLOAD", "before"}}));
    WriteBytes(root / "second.iso", MakeLogicalIso({{"PAYLOAD", "after"}}));
    auto reader = std::make_shared<DiscSource>();
    reader->SetCacheBudget(3, 128);
    REQUIRE(reader->Open((root / "first.iso").string()));
    const auto mounted = MakeDiscMount(reader);
    REQUIRE(mounted);
    core::JobSystem jobs(1);
    std::promise<void> release;
    std::promise<std::string> result;
    auto ready = release.get_future().share();
    jobs.SubmitAsync([ready](u32) { ready.wait(); });
    reader->ReadFileAsync("payload", jobs, [&](const auto& bytes) { result.set_value(bytes ? AsString(*bytes) : ""); });
    const auto reopened = reader->Open((root / "second.iso").string());
    release.set_value();
    REQUIRE(reopened);
    CHECK(result.get_future().get() == "before");
    CHECK(ReadAll(**mounted, "payload") == "before");
    CHECK(reader->ReadFile("payload") == AsBytes("after"));
    CHECK(reader->CacheStats().max_entries == 3);
    CHECK(reader->CacheStats().max_bytes == 128);
}

TEST_CASE("disc bulk sector reads match byte-for-byte across layouts, offsets, and multi-batch spans") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();

    // >2 MiB payload forces multiple bulk batches in both IsoMount and SectorFile (stride 2352).
    constexpr usize kPayloadBytes = 2u * 1024u * 1024u + 3u * kSectorBytes + 137u;
    std::string payload(kPayloadBytes, '\0');
    for (usize i = 0; i < kPayloadBytes; ++i) {
        payload[i] = static_cast<char>((i * 131u + 17u) & 0xFFu);
    }

    // 1000-sector Mode-2 stream (exceeds the 891-sector chunk in Sectors()).
    constexpr usize kStreamSectors = 1000u;
    std::string str_logical(kStreamSectors * kSectorBytes, '\0');
    for (usize s = 0; s < kStreamSectors; ++s) {
        str_logical[s * kSectorBytes] = static_cast<char>(s & 0xFFu);
        str_logical[s * kSectorBytes + 1u] = static_cast<char>((s >> 8u) & 0xFFu);
        str_logical[s * kSectorBytes + kSectorBytes - 1u] = static_cast<char>((s * 37u) & 0xFFu);
    }

    const auto iso = MakeLogicalIso({{"BIN/BULK.EMI", payload}, {"BIN/BULK.STR", str_logical}});
    for (const auto layout : {IsoLayout::Cooked2048, IsoLayout::Mode22336, IsoLayout::Mode22352}) {
        const fs::path image_path = root / (layout == IsoLayout::Cooked2048  ? "b2048.iso"
                                            : layout == IsoLayout::Mode22336 ? "b2336.bin"
                                                                             : "b2352.bin");
        WriteBytes(image_path, WrapIso(iso, layout));

        auto source = std::make_shared<DiscSource>();
        REQUIRE(source->Open(image_path.string()));

        // Full read and prefix read (exercises DiscSource::ReadFilePrefix cache miss + hit paths).
        const auto full = source->ReadFile("bin/bulk.emi");
        REQUIRE(full.has_value());
        REQUIRE(full->size() == kPayloadBytes);
        CHECK(std::memcmp(full->data(), payload.data(), kPayloadBytes) == 0);
        const auto cached_prefix = source->ReadFilePrefix("bin/bulk.emi", kSectorBytes + 55u);
        REQUIRE(cached_prefix.has_value());
        REQUIRE(cached_prefix->size() == kSectorBytes + 55u);
        CHECK(std::memcmp(cached_prefix->data(), payload.data(), cached_prefix->size()) == 0);

        // Direct ByteSource unaligned multi-sector reads spanning 1, 2, many, and multi-batch sectors.
        const auto mount = MakeDiscMount(source);
        REQUIRE(mount.has_value());
        const auto view = (*mount)->Open("bin/bulk.emi");
        REQUIRE(view.has_value());
        const std::array<std::pair<u64, usize>, 5> ranges = {{
            {0u, 1u},
            {kSectorBytes - 13u, 29u},
            {137u, 5u * kSectorBytes + 503u},
            {2000u, kPayloadBytes - 2000u},
            {kPayloadBytes - 17u, 100u},
        }};
        for (const auto& [off, req] : ranges) {
            std::vector<byte> buf(req, byte{0xCC});
            const auto got = (*view)->ReadAt(off, buf);
            REQUIRE(got.has_value());
            const usize expected = static_cast<usize>(std::min<u64>(req, kPayloadBytes - off));
            CHECK(*got == expected);
            CHECK(std::memcmp(buf.data(), payload.data() + off, expected) == 0);
        }

        // Unaligned reads directly on Mode-2 2336-byte subheader+payload stream.
        if (layout != IsoLayout::Cooked2048) {
            const auto entry = source->FindFile("bin/bulk.str");
            REQUIRE(entry.has_value());
            usize visited = 0u;
            Sectors(*source, *entry, [&](ByteSpan raw) {
                REQUIRE(raw.size() == 2336u);
                CHECK(std::to_integer<u8>(raw[8]) == static_cast<u8>(visited & 0xFFu));
                CHECK(std::to_integer<u8>(raw[9]) == static_cast<u8>((visited >> 8u) & 0xFFu));
                CHECK(std::to_integer<u8>(raw[8u + kSectorBytes - 1u]) == static_cast<u8>((visited * 37u) & 0xFFu));
                ++visited;
            });
            CHECK(visited == kStreamSectors);

            const auto str_view = source->OpenStream("bin/bulk.str");
            REQUIRE(str_view.has_value());
            std::vector<byte> span_buf(2336u * 3u + 500u);
            const u64 str_off = 2336u * 10u + 777u;
            const auto got = (*str_view)->ReadAt(str_off, span_buf);
            REQUIRE(got == span_buf.size());
            // Verify first byte of sector 11 payload sits at offset (2336 - 777) + 8 inside span_buf.
            const usize s11_in_buf = (2336u - 777u) + 8u;
            CHECK(std::to_integer<u8>(span_buf[s11_in_buf]) == 11u);
            CHECK(std::to_integer<u8>(span_buf[s11_in_buf + 1u]) == 0u);
            CHECK(std::to_integer<u8>(span_buf[s11_in_buf + kSectorBytes - 1u]) ==
                  static_cast<u8>((11u * 37u) & 0xFFu));

            // Multi-batch Mode-2 stream read spanning across the 891-sector bulk boundary.
            std::vector<byte> big_str(2336u * 950u + 123u);
            const u64 big_off = 2336u * 5u + 1999u;
            REQUIRE((*str_view)->ReadAt(big_off, big_str) == big_str.size());
            const usize s910_in_buf = (2336u - 1999u) + (904u * 2336u) + 8u;
            CHECK(std::to_integer<u8>(big_str[s910_in_buf]) == static_cast<u8>(910u & 0xFFu));
            CHECK(std::to_integer<u8>(big_str[s910_in_buf + 1u]) == static_cast<u8>((910u >> 8u) & 0xFFu));
            CHECK(std::to_integer<u8>(big_str[s910_in_buf + kSectorBytes - 1u]) ==
                  static_cast<u8>((910u * 37u) & 0xFFu));

            // Exercise SectorFile bulk reads directly via OpenFile on a stream entry.
            const auto sector_view = source->OpenFile("bin/bulk.str");
            REQUIRE(sector_view.has_value());
            std::vector<byte> sector_buf(str_logical.size() - 333u);
            REQUIRE((*sector_view)->ReadAt(333u, sector_buf) == sector_buf.size());
            CHECK(std::memcmp(sector_buf.data(), str_logical.data() + 333u, sector_buf.size()) == 0);
        }
    }
}
