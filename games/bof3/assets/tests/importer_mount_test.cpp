#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/import/disc_mount.hpp>
#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/assets/import/streams.hpp>
#include <bof3/assets/import/virtual_emi.hpp>
#include <bof3/assets/schema/types.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <expected>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <future>
#include <initializer_list>
#include <memory>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace bof3;
using namespace bof3::assets::import;
using bof3::assets::formats::EmiArchive;
using bof3::assets::formats::EmiEntry;
using core::StoreLe;
using io::ByteSource;
using io::DirEntry;
using io::EntryInfo;
using io::MakeMemoryMount;
using io::Mount;
using io::NamedBytes;
using io::Vfs;
using io::VfsError;

constexpr usize kSectorBytes = 2048u;
constexpr std::string_view kArchivePath = "bin/area001.emi";

std::vector<byte> ToBytes(std::string_view text) {
    std::vector<byte> out(text.size());
    std::memcpy(out.data(), text.data(), text.size());
    return out;
}

std::string AsString(const std::vector<byte>& bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

void WriteBytes(const fs::path& path, const std::vector<byte>& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    if (!bytes.empty())
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void WriteFile(const fs::path& path, std::string_view bytes) {
    WriteBytes(path, ToBytes(bytes));
}

std::string ReadAll(const Mount& mount, std::string_view path) {
    auto source = mount.Open(path);
    if (!source) return "<error>";
    std::string out(static_cast<usize>((*source)->size()), '\0');
    const auto read = (*source)->ReadAt(0, std::as_writable_bytes(std::span(out)));
    return read && *read == out.size() ? out : "<short>";
}

u32 FirstWord(std::span<const byte> payload) {
    u32 value = 0;
    for (usize i = 0; i < payload.size() && i < 4; ++i) value |= std::to_integer<u32>(payload[i]) << (i * 8);
    return value;
}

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
    for (auto& child : parent.children)
        if (child.directory && child.name == name) return child;
    parent.children.push_back({std::string(name), true, {}, {}, 0});
    return parent.children.back();
}

void InsertIsoFile(IsoNode& root, std::string_view path, std::string bytes) {
    const usize slash = path.find('/');
    if (slash == std::string_view::npos) {
        root.children.push_back({std::string(path), false, std::move(bytes), {}, 0});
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

void WriteIsoDirectory(std::vector<byte>& iso, const IsoNode& node) {
    usize cursor = static_cast<usize>(node.lba) * kSectorBytes;
    for (const auto& child : node.children) {
        std::string name = child.name;
        for (char& ch : name) ch = static_cast<char>(std::toupper(static_cast<u8>(ch)));
        if (!child.directory) name += ";1";
        const usize rec_len = (33u + name.size() + 1u) & ~usize{1u};
        iso[cursor] = static_cast<byte>(rec_len);
        StoreLe<u32>(iso.data() + cursor + 2u, child.lba);
        StoreLe<u32>(iso.data() + cursor + 10u,
                     child.directory ? static_cast<u32>(kSectorBytes) : static_cast<u32>(child.bytes.size()));
        iso[cursor + 25u] = child.directory ? byte{0x02} : byte{0x00};
        iso[cursor + 32u] = static_cast<byte>(name.size());
        std::memcpy(iso.data() + cursor + 33u, name.data(), name.size());
        cursor += rec_len;
        if (child.directory)
            WriteIsoDirectory(iso, child);
        else if (!child.bytes.empty())
            std::memcpy(iso.data() + static_cast<usize>(child.lba) * kSectorBytes, child.bytes.data(),
                        child.bytes.size());
    }
}

std::vector<byte> MakeLogicalIso(const std::vector<SyntheticFile>& files) {
    IsoNode root{"", true, {}, {}, 17u};
    for (const auto& file : files) InsertIsoFile(root, file.path, file.bytes);
    const u32 sectors = std::max<u32>(AssignIsoLbas(root, 18u), 19u);
    std::vector<byte> iso(static_cast<usize>(sectors) * kSectorBytes, byte{0});
    const usize pvd = 16u * kSectorBytes;
    iso[pvd] = byte{0x01};
    std::memcpy(iso.data() + pvd + 1u, "CD001", 5u);
    iso[pvd + 6u] = byte{0x01};
    StoreLe<u32>(iso.data() + pvd + 158u, 17u);
    StoreLe<u32>(iso.data() + pvd + 166u, static_cast<u32>(kSectorBytes));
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
    std::vector<byte> out(sectors * stride, byte{0});
    for (usize i = 0; i < sectors; ++i) {
        byte* dest = out.data() + i * stride;
        if (layout == IsoLayout::Mode22352) std::memcpy(dest, kSync.data(), kSync.size());
        std::memcpy(dest + data_offset - 8u, kSubheader.data(), kSubheader.size());
        std::memcpy(dest + data_offset, logical.data() + i * kSectorBytes, kSectorBytes);
    }
    return out;
}

EmiArchive MakeArchive() {
    using namespace bof3::assets::formats;
    EmiArchive archive;
    archive.version = 0x76543210;
    archive.magic = {byte{'M'}, byte{'A'}, byte{'T'}, byte{'H'}, byte{'_'}, byte{'T'}, byte{'B'}, byte{'L'}};
    archive.header_padding.assign(kEmiSectorSize - kEmiHeaderSize - 3 * kEmiTocEntrySize, byte{0xd7});
    archive.trailing_padding.assign(kEmiSectorSize, byte{0xa5});

    auto make_entry = [](u32 ram_ptr, u32 first_word, u16 file_type, u16 unknown, std::vector<byte> payload, byte pad) {
        EmiEntry entry{0, 0, ram_ptr, first_word, file_type, unknown, std::move(payload), {}};
        entry.padding.assign(kEmiSectorSize - entry.payload.size(), pad);
        return entry;
    };
    archive.entries = {
        make_entry(0x80100100, 0x11111111, 2, 0xa100, ToBytes("table"), byte{0x31}),
        make_entry(0x80100200, 0xdeadbeef, 1, 0xa101,
                   {byte{0x27}, byte{0xbd}, byte{0xff}, byte{0xe8}, byte{0xaf}, byte{0xbf}, byte{0x00}, byte{0x1c}},
                   byte{0x32}),
        make_entry(0x80100300, 0xcafebabe, 0, 0xa102, ToBytes("data"), byte{0x33}),
    };
    return ParseEmi(EncodeEmi(archive));
}

std::shared_ptr<const Mount> MemoryMount(std::vector<NamedBytes> files) {
    auto made = MakeMemoryMount(std::move(files));
    if (!made) throw std::logic_error("test memory mount rejected");
    return *made;
}

Vfs MakeVfs(std::initializer_list<NamedBytes> files) {
    Vfs table;
    table.Add(MemoryMount(std::vector<NamedBytes>(files)));
    return table;
}

EmiSlotClassifier ClassifyByType() {
    return [](usize, const EmiEntry& entry) {
        if (entry.file_type == 1) return EmiSlotKind::OpaqueCode;
        if (entry.file_type == 2) return EmiSlotKind::Table;
        return EmiSlotKind::Data;
    };
}

void CheckEntryEqual(const EmiEntry& actual, const EmiEntry& expected, bool check_offset = true) {
    if (check_offset) CHECK(actual.offset == expected.offset);
    CHECK(actual.size == expected.size);
    CHECK(actual.ram_ptr == expected.ram_ptr);
    CHECK(actual.first_word == expected.first_word);
    CHECK(actual.file_type == expected.file_type);
    CHECK(actual.table_unknown == expected.table_unknown);
    CHECK(actual.payload == expected.payload);
    CHECK(actual.padding == expected.padding);
}

void CheckArchiveEqual(const EmiArchive& actual, const EmiArchive& expected) {
    CHECK(actual.version == expected.version);
    CHECK(actual.magic == expected.magic);
    CHECK(actual.header_padding == expected.header_padding);
    CHECK(actual.trailing_padding == expected.trailing_padding);
    REQUIRE(actual.entries.size() == expected.entries.size());
    for (usize i = 0; i < expected.entries.size(); ++i) CheckEntryEqual(actual.entries[i], expected.entries[i]);
}

void CheckError(const std::expected<EmiArchive, VirtualEmiError>& result, VirtualEmiErrorCode code) {
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == code);
    CHECK_FALSE(result.error().message.empty());
}

class BrokenMount final : public Mount {
public:
    std::expected<EntryInfo, VfsError> Stat(std::string_view) const override {
        return std::unexpected(VfsError::Corrupt);
    }
    std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view) const override {
        return std::unexpected(VfsError::Corrupt);
    }
    std::expected<std::vector<DirEntry>, VfsError> List(std::string_view) const override {
        return std::unexpected(VfsError::Corrupt);
    }
};

class TrackedSizeSource final : public ByteSource {
public:
    TrackedSizeSource(u64 size, std::shared_ptr<usize> reads) : m_size(size), m_reads(std::move(reads)) {}
    u64 size() const noexcept override { return m_size; }
    std::expected<usize, io::ReadError> ReadAt(u64, std::span<byte>) const override {
        ++*m_reads;
        return std::unexpected(io::ReadError::SourceFailed);
    }

private:
    u64 m_size;
    std::shared_ptr<usize> m_reads;
};

class SyntheticSizeMount final : public Mount {
public:
    SyntheticSizeMount(u64 declared_size, u64 source_size, bool fail_open = false)
        : m_declared(declared_size), m_source(source_size), m_fail_open(fail_open),
          m_reads(std::make_shared<usize>(0)) {}
    std::expected<EntryInfo, VfsError> Stat(std::string_view path) const override {
        if (path == "emi/bin/area001.emi") return EntryInfo{0, true};
        if (path == "emi/bin/area001.emi/0.bin") return EntryInfo{m_declared, false};
        return std::unexpected(VfsError::NotFound);
    }
    std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view path) const override {
        if (path != "emi/bin/area001.emi/0.bin") return std::unexpected(VfsError::NotFound);
        ++open_calls;
        if (m_fail_open) return std::unexpected(VfsError::Io);
        return std::make_unique<TrackedSizeSource>(m_source, m_reads);
    }
    std::expected<std::vector<DirEntry>, VfsError> List(std::string_view directory) const override {
        if (directory == "emi/bin/area001.emi") return std::vector<DirEntry>{{"0.bin", false}};
        return std::unexpected(VfsError::NotFound);
    }

    mutable usize open_calls = 0;
    usize Reads() const { return *m_reads; }

private:
    u64 m_declared;
    u64 m_source;
    bool m_fail_open;
    std::shared_ptr<usize> m_reads;
};

void VerifyBulkLayout(const fs::path& root, IsoLayout layout, const std::vector<byte>& iso, const std::string& payload,
                      const std::string& str_logical, usize stream_sectors) {
    std::string_view filename = "b2352.bin";
    if (layout == IsoLayout::Cooked2048) {
        filename = "b2048.iso";
    } else if (layout == IsoLayout::Mode22336) {
        filename = "b2336.bin";
    }
    const fs::path image_path = root / filename;
    WriteBytes(image_path, WrapIso(iso, layout));

    auto source = std::make_shared<DiscSource>();
    REQUIRE(source->Open(image_path.string()));
    const auto full = source->ReadFile("bin/bulk.emi");
    REQUIRE(full.has_value());
    REQUIRE(full->size() == payload.size());
    CHECK(std::memcmp(full->data(), payload.data(), payload.size()) == 0);
    const auto cached_prefix = source->ReadFilePrefix("bin/bulk.emi", kSectorBytes + 55u);
    REQUIRE(cached_prefix.has_value());
    REQUIRE(cached_prefix->size() == kSectorBytes + 55u);
    CHECK(std::memcmp(cached_prefix->data(), payload.data(), cached_prefix->size()) == 0);

    const auto mount = MakeDiscMount(source);
    REQUIRE(mount.has_value());
    const auto view = (*mount)->Open("bin/bulk.emi");
    REQUIRE(view.has_value());
    const std::array<std::pair<u64, usize>, 5> ranges = {{{0u, 1u},
                                                          {kSectorBytes - 13u, 29u},
                                                          {137u, 5u * kSectorBytes + 503u},
                                                          {2000u, payload.size() - 2000u},
                                                          {payload.size() - 17u, 100u}}};
    for (const auto& [off, req] : ranges) {
        std::vector<byte> buf(req, byte{0xCC});
        const auto got = (*view)->ReadAt(off, buf);
        REQUIRE(got.has_value());
        const usize expected = static_cast<usize>(std::min<u64>(req, payload.size() - off));
        CHECK(*got == expected);
        CHECK(std::memcmp(buf.data(), payload.data() + off, expected) == 0);
    }

    if (layout == IsoLayout::Cooked2048) return;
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
    CHECK(visited == stream_sectors);

    const auto str_view = source->OpenStream("bin/bulk.str");
    REQUIRE(str_view.has_value());
    std::vector<byte> span_buf(2336u * 3u + 500u);
    REQUIRE((*str_view)->ReadAt(2336u * 10u + 777u, span_buf) == span_buf.size());
    const usize s11 = (2336u - 777u) + 8u;
    CHECK(std::to_integer<u8>(span_buf[s11]) == 11u);
    CHECK(std::to_integer<u8>(span_buf[s11 + 1u]) == 0u);
    CHECK(std::to_integer<u8>(span_buf[s11 + kSectorBytes - 1u]) == static_cast<u8>((11u * 37u) & 0xFFu));

    std::vector<byte> big_str(2336u * 950u + 123u);
    REQUIRE((*str_view)->ReadAt(2336u * 5u + 1999u, big_str) == big_str.size());
    const usize s910 = (2336u - 1999u) + (904u * 2336u) + 8u;
    CHECK(std::to_integer<u8>(big_str[s910]) == static_cast<u8>(910u & 0xFFu));
    CHECK(std::to_integer<u8>(big_str[s910 + 1u]) == static_cast<u8>((910u >> 8u) & 0xFFu));
    CHECK(std::to_integer<u8>(big_str[s910 + kSectorBytes - 1u]) == static_cast<u8>((910u * 37u) & 0xFFu));

    const auto sector_view = source->OpenFile("bin/bulk.str");
    REQUIRE(sector_view.has_value());
    std::vector<byte> sector_buf(str_logical.size() - 333u);
    REQUIRE((*sector_view)->ReadAt(333u, sector_buf) == sector_buf.size());
    CHECK(std::memcmp(sector_buf.data(), str_logical.data() + 333u, sector_buf.size()) == 0);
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

    Vfs vfs;
    vfs.Add(*mounted);
    const auto file = mount.Stat("bin/area001.emi");
    const auto directory = mount.Stat("bin");
    const auto alias = vfs.Stat("BIN/AREA001.EMI;1");
    REQUIRE((file && directory && alias));
    CHECK(file->size == 11);
    CHECK(directory->directory);
    CHECK(alias->size == file->size);
    CHECK(ReadAll(mount, "bin/area001.emi") == "field-bytes");
    CHECK(ReadAll(mount, "slus_004.22") == "PS-X EXE");
    CHECK(mount.Open("bin/missing.emi") == std::unexpected(VfsError::NotFound));
    CHECK(mount.Stat("bin/missing.emi") == std::unexpected(VfsError::NotFound));

    const auto root_list = mount.List("");
    REQUIRE(root_list.has_value());
    CHECK(std::ranges::find(*root_list, DirEntry{"bin", true}) != root_list->end());
    const auto bin_list = mount.List("bin");
    REQUIRE(bin_list.has_value());
    CHECK(std::ranges::find(*bin_list, DirEntry{"area001.emi", false}) != bin_list->end());
    CHECK(mount.List("missing") == std::unexpected(VfsError::NotFound));

    reader.reset();
    REQUIRE(vfs.Stat("bin/area002.emi"));
    CHECK(ReadAll(mount, "bin/area002.emi") == "second");
    CHECK(vfs.Stat("bin/area002.emi")->size == 6);
}

TEST_CASE("disc mount rejects missing reader and reads real disc when available") {
    CHECK(MakeDiscMount(nullptr) == std::unexpected(VfsError::Io));
    CHECK(MakeDiscMount(std::make_shared<DiscCueReader>()) == std::unexpected(VfsError::Io));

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
    REQUIRE((*opened_source)->ReadAt(0, std::as_writable_bytes(std::span(actual))) == actual.size());
    CHECK(actual == AsString(*expected));
}

TEST_CASE("disc source resolves extracted folders, partial overlays, and ambiguous cues") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    WriteFile(root / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_004.22;1\n");
    WriteFile(root / "SLUS_004.22", "PS-X EXE");
    WriteFile(root / "BIN/AREA001.EMI", "host-bytes");
    WriteFile(root / "broken.cue", "not a cue file\n");
    WriteFile(root / "missing.cue", "FILE \"gone.bin\" BINARY\n  TRACK 01 MODE2/2352\n");

    DiscSource source;
    REQUIRE(source.Open(root.string()));
    CHECK(source.IsDirectory());
    CHECK_FALSE(source.HasImage());
    CHECK(source.FindFile("bin/area001.emi").has_value());
    CHECK(source.ReadFile("bin/area001.emi") == ToBytes("host-bytes"));
    CHECK(DiscCueReader{}.Open(root.string()).has_value());

    fs::remove(root / "broken.cue");
    fs::remove(root / "missing.cue");
    WriteBytes(root / "data.img", MakeLogicalIso({{"BIN/AREA001.EMI", "ignored"}, {"BIN/OTHER.EMI", "from-image"}}));
    REQUIRE(source.Open(root.string()));
    CHECK((source.IsDirectory() && source.HasImage()));
    CHECK(source.ReadFile("bin/area001.emi") == ToBytes("host-bytes"));
    CHECK(source.ReadFile("bin/other.emi") == ToBytes("from-image"));

    const auto overlay_dir = root / "overlay";
    WriteBytes(overlay_dir / "disc.iso", MakeLogicalIso({{"SYSTEM.CNF", "image-cnf"},
                                                         {"SLUS_004.22", "PS-X EXE"},
                                                         {"BIN/FROM_IMAGE.EMI", "image-data"},
                                                         {"BIN/OVERRIDE.EMI", "image-override"}}));
    WriteFile(overlay_dir / "SYSTEM.CNF", "host-cnf");
    WriteFile(overlay_dir / "BIN/OVERRIDE.EMI", "host-override-bytes");
    REQUIRE(source.Open(overlay_dir.string()));
    CHECK((source.HasImage() && source.HasHostFiles() && source.HostPath("system.cnf").has_value()));
    CHECK_FALSE(source.HostPath("slus_004.22").has_value());
    CHECK(source.ReadFile("system.cnf") == ToBytes("host-cnf"));
    CHECK(source.ReadFile("slus_004.22") == ToBytes("PS-X EXE"));
    CHECK(source.ReadFile("bin/override.emi") == ToBytes("host-override-bytes"));
    CHECK(source.ReadFile("bin/from_image.emi") == ToBytes("image-data"));
    CHECK(source.FindFile("bin/override.emi")->size == 19u);

    DiscSource via_bin;
    REQUIRE(via_bin.Open((overlay_dir / "BIN").string()));
    CHECK(via_bin.ReadFile("bin/from_image.emi") == ToBytes("image-data"));
    CHECK(via_bin.ReadFile("bin/override.emi") == ToBytes("host-override-bytes"));
}

TEST_CASE("disc source rejects ambiguous images and keeps anchored image across replacement") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    const auto iso = MakeLogicalIso({{"HELLO.TXT", "hello world"}});

    WriteBytes(root / "cue_pair/track.bin", iso);
    WriteFile(root / "cue_pair/game.cue", "FILE \"track.bin\" BINARY\n  TRACK 01 MODE2/2352\n");
    DiscSource cue_source;
    REQUIRE(cue_source.Open((root / "cue_pair").string()));
    CHECK(cue_source.ReadFile("hello.txt") == ToBytes("hello world"));

    WriteBytes(root / "multi/a.iso", iso);
    WriteBytes(root / "multi/b.iso", iso);
    const auto multi = DiscSource{}.Open((root / "multi").string());
    CHECK_FALSE(multi.has_value());
    if (!multi) CHECK(multi.error().find("multiple") != std::string::npos);

    WriteBytes(root / "mixed/track.bin", iso);
    WriteBytes(root / "mixed/extra.iso", iso);
    WriteFile(root / "mixed/game.cue", "FILE \"track.bin\" BINARY\n");
    const auto mixed = DiscSource{}.Open((root / "mixed").string());
    CHECK_FALSE(mixed.has_value());
    if (!mixed) CHECK(mixed.error().find("multiple") != std::string::npos);

    WriteBytes(root / "disc.iso", iso);
    DiscSource anchored;
    REQUIRE(anchored.Open((root / "disc.iso").string()));
    std::error_code ec;
    fs::rename(root / "disc.iso", root / "moved.iso", ec);
    REQUIRE_FALSE(ec);
    WriteBytes(root / "disc.iso", MakeLogicalIso({{"HELLO.TXT", "replacement"}}));
    CHECK(anchored.ReadFile("hello.txt") == ToBytes("hello world"));
    CHECK(anchored.ReadFilePrefix("hello.txt", 5u) == ToBytes("hello"));
    std::array<byte, 5> identity{};
    REQUIRE(anchored.ReadImage(16u * kSectorBytes + 1u, identity).has_value());
    CHECK(std::memcmp(identity.data(), "CD001", 5u) == 0);
}

TEST_CASE("disc source preserves 2048/2352/2336 layouts and XA sectors") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    std::string str_logical("XA-SECTOR-0", 11u);
    str_logical.resize(kSectorBytes, '\x11');
    const usize second = str_logical.size();
    str_logical.append("XA-SECTOR-1", 11u);
    str_logical.resize(2u * kSectorBytes, '\x22');

    constexpr struct {
        IsoLayout layout;
        const char* name;
        u32 stride;
        u32 offset;
    } kLayouts[] = {{IsoLayout::Cooked2048, "l2048.iso", 2048, 0},
                    {IsoLayout::Mode22352, "l2352.bin", 2352, 24},
                    {IsoLayout::Mode22336, "l2336.bin", 2336, 8}};
    for (const auto& [layout, name, stride, data_offset] : kLayouts) {
        const auto path = root / name;
        WriteBytes(path,
                   WrapIso(MakeLogicalIso({{"HELLO.TXT", "hello world"}, {"BIN/TEST.STR", str_logical}}), layout));
        DiscSource source;
        REQUIRE(source.Open(path.string()));
        CHECK(source.SectorSize() == stride);
        CHECK(source.SectorDataOffset() == data_offset);
        CHECK(source.HasRawXaSectors() == (layout != IsoLayout::Cooked2048));
        CHECK(source.ReadFile("hello.txt") == ToBytes("hello world"));
        CHECK(source.ReadFilePrefix("hello.txt", 5u) == ToBytes("hello"));
        usize visits = 0;
        Sectors(source, *source.FindFile("bin/test.str"), [&](ByteSpan raw) {
            REQUIRE(raw.size() == 2336u);
            CHECK(std::memcmp(raw.data() + 8u, str_logical.data() + (visits == 0 ? 0u : second), 11u) == 0);
            ++visits;
        });
        CHECK(visits == (layout == IsoLayout::Cooked2048 ? 0u : 2u));
    }

    for (const auto& [layout, name] :
         {std::pair{IsoLayout::Mode22352, "host_2352"}, std::pair{IsoLayout::Mode22336, "host_2336"}}) {
        const fs::path folder = root / name;
        WriteFile(folder / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_004.22;1\n");
        WriteFile(folder / "SLUS_004.22", "PS-X EXE");
        WriteBytes(folder / "BIN/TEST.STR", WrapIso(ToBytes(str_logical), layout));
        DiscSource source;
        REQUIRE(source.Open(folder.string()));
        CHECK(source.IsDirectory());
        const auto entry = source.FindFile("bin/test.str");
        REQUIRE(entry.has_value());
        CHECK(entry->size == 2u * kSectorBytes);
        usize visits = 0;
        Sectors(source, *entry, [&](ByteSpan raw) {
            REQUIRE(raw.size() == 2336u);
            CHECK(std::memcmp(raw.data() + 8u, str_logical.data() + (visits == 0 ? 0u : second), 11u) == 0);
            ++visits;
        });
        CHECK(visits == 2u);
    }
}

TEST_CASE("disc views outlive the reader and read unaligned unicode paths") {
    const fixtures::TemporaryDirectory temporary;
    const auto unicode_dir = temporary.Path() / u8"東京 - Café";
    std::string contents(kSectorBytes - 2, 'x');
    contents += "payload";
    for (const auto layout : {IsoLayout::Cooked2048, IsoLayout::Mode22336, IsoLayout::Mode22352}) {
        WriteBytes(unicode_dir / "DATA.BIN", WrapIso(MakeLogicalIso({{"BIN/TEST.EMI", contents}}), layout));
        WriteFile(unicode_dir / "read.CUE", "FILE \"data.bin\" BINARY\n  TRACK 01 MODE2/2352\n");
        auto source = std::make_shared<DiscSource>();
        REQUIRE(source->Open(core::PathToUtf8(unicode_dir / "read.CUE")));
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

TEST_CASE("disc index rejects corrupt images and queued reads survive reopen") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    const auto valid = MakeLogicalIso({{"BIN/HELLO.TXT", "intact"}});
    WriteBytes(root / "ok.iso", valid);
    DiscSource source;
    REQUIRE(source.Open((root / "ok.iso").string()));
    for (u32 corruption = 0; corruption < 4; ++corruption) {
        auto image = valid;
        constexpr usize kDir = 17 * kSectorBytes;
        if (corruption == 0)
            StoreLe<u32>(image.data() + kDir + 2, 17);
        else if (corruption == 1)
            StoreLe<u32>(image.data() + kDir + 10, 0xffffffffu);
        else if (corruption == 2)
            image[kDir + 32] = byte{255};
        else
            StoreLe<u32>(image.data() + 18 * kSectorBytes + 2, 100);
        WriteBytes(root / "bad.iso", image);
        CHECK_FALSE(source.Open((root / "bad.iso").string()));
        CHECK(source.ReadFile("bin/hello.txt") == ToBytes("intact"));
    }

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
    CHECK(reader->ReadFile("payload") == ToBytes("after"));
    CHECK(reader->CacheStats().max_entries == 3);
    CHECK(reader->CacheStats().max_bytes == 128);
}

TEST_CASE("disc bulk sector reads match byte-for-byte across layouts and multi-batch spans") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    constexpr usize kPayloadBytes = 2u * 1024u * 1024u + 3u * kSectorBytes + 137u;
    std::string payload(kPayloadBytes, '\0');
    for (usize i = 0; i < kPayloadBytes; ++i) payload[i] = static_cast<char>((i * 131u + 17u) & 0xFFu);

    constexpr usize kStreamSectors = 1000u;
    std::string str_logical(kStreamSectors * kSectorBytes, '\0');
    for (usize s = 0; s < kStreamSectors; ++s) {
        str_logical[s * kSectorBytes] = static_cast<char>(s & 0xFFu);
        str_logical[s * kSectorBytes + 1u] = static_cast<char>((s >> 8u) & 0xFFu);
        str_logical[s * kSectorBytes + kSectorBytes - 1u] = static_cast<char>((s * 37u) & 0xFFu);
    }

    const auto iso = MakeLogicalIso({{"BIN/BULK.EMI", payload}, {"BIN/BULK.STR", str_logical}});
    for (const auto layout : {IsoLayout::Cooked2048, IsoLayout::Mode22336, IsoLayout::Mode22352})
        VerifyBulkLayout(root, layout, iso, payload, str_logical, kStreamSectors);
}

TEST_CASE("virtual_emi: missing, same-size, resized, and fixed-layout overlays") {
    const auto original = MakeArchive();
    auto archive = MakeArchive();
    const auto original_bytes = bof3::assets::formats::EncodeEmi(original);

    const auto unchanged = ResolveVirtualEmi(archive, Vfs{}, kArchivePath, ClassifyByType());
    REQUIRE(unchanged.has_value());
    CheckArchiveEqual(*unchanged, original);
    CheckArchiveEqual(archive, original);

    const auto sparse = ResolveVirtualEmi(archive, MakeVfs({{"EMI/BIN/AREA001.EMI/0.BIN", ToBytes("new!!")}}),
                                          "BIN\\Area001.emi", ClassifyByType());
    REQUIRE(sparse.has_value());
    const auto expected_payload = ToBytes("new!!");
    CHECK(sparse->entries[0].payload == expected_payload);
    CHECK(sparse->entries[0].first_word == FirstWord(expected_payload));
    CHECK(sparse->entries[0].ram_ptr == original.entries[0].ram_ptr);
    CHECK(sparse->entries[0].file_type == original.entries[0].file_type);
    CHECK(sparse->entries[0].table_unknown == original.entries[0].table_unknown);
    CHECK(sparse->entries[0].padding == original.entries[0].padding);
    CheckEntryEqual(sparse->entries[1], original.entries[1]);
    CheckEntryEqual(sparse->entries[2], original.entries[2]);
    const auto result_bytes = bof3::assets::formats::EncodeEmi(*sparse);
    const auto payload_at = static_cast<usize>(original.entries[0].offset);
    for (usize i = 0; i < original_bytes.size(); ++i) {
        const bool target_payload = i >= payload_at && i < payload_at + expected_payload.size();
        const bool target_word =
            i >= bof3::assets::formats::kEmiHeaderSize + 8 && i < bof3::assets::formats::kEmiHeaderSize + 12;
        if (!target_payload && !target_word) REQUIRE(result_bytes[i] == original_bytes[i]);
    }
    CheckArchiveEqual(archive, original);

    std::vector<byte> wide(bof3::assets::formats::kEmiSectorSize + 2, byte{0x44});
    const auto resized = ResolveVirtualEmi(
        archive, MakeVfs({{"emi/bin/area001.emi/0.bin", wide}, {"emi/bin/area001.emi/2.bin", ToBytes("resized-data")}}),
        kArchivePath, ClassifyByType());
    REQUIRE(resized.has_value());
    CHECK(resized->entries[0].payload == wide);
    CHECK(resized->entries[0].first_word == 0x44444444);
    CheckEntryEqual(resized->entries[1], original.entries[1], false);
    CHECK(resized->entries[2].payload == ToBytes("resized-data"));
    CHECK(resized->entries[2].first_word == FirstWord(ToBytes("resized-data")));
    const auto reparsed = bof3::assets::formats::ParseEmi(bof3::assets::formats::EncodeEmi(*resized));
    CHECK(reparsed.entries[1].offset == 3 * bof3::assets::formats::kEmiSectorSize);
    CheckArchiveEqual(archive, original);

    VirtualEmiOptions fixed;
    fixed.layout = EmiLayout::Fixed;
    const auto accepted = ResolveVirtualEmi(archive, MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("new!!")}}),
                                            kArchivePath, ClassifyByType(), fixed);
    REQUIRE(accepted.has_value());
    CHECK(accepted->entries[0].payload == ToBytes("new!!"));
    CheckError(ResolveVirtualEmi(archive, MakeVfs({{"emi/bin/area001.emi/2.bin", ToBytes("resized-data")}}),
                                 kArchivePath, ClassifyByType(), fixed),
               VirtualEmiErrorCode::InvalidOverlay);
    CheckArchiveEqual(archive, original);
}

TEST_CASE("virtual_emi: rejects code slots, invalid overlays, and malformed paths atomically") {
    const auto original = MakeArchive();
    auto archive = MakeArchive();
    const auto expect_err = [&](const Vfs& files, std::string_view path, VirtualEmiErrorCode code,
                                const EmiSlotClassifier& classify, const VirtualEmiOptions& opts = {}) {
        CheckError(ResolveVirtualEmi(archive, files, path, classify, opts), code);
        CheckArchiveEqual(archive, original);
    };

    expect_err(
        MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("valid")}, {"emi/bin/area001.emi/1.bin", ToBytes("code!")}}),
        kArchivePath, VirtualEmiErrorCode::NotReplaceable, ClassifyByType());
    expect_err(MakeVfs({{"emi/bin/area001.emi/0.txt", ToBytes("x")}}), kArchivePath,
               VirtualEmiErrorCode::InvalidOverlay, ClassifyByType());
    expect_err(MakeVfs({{"emi/bin/area001.emi/slot.bin", ToBytes("x")}}), kArchivePath,
               VirtualEmiErrorCode::InvalidOverlay, ClassifyByType());
    expect_err(MakeVfs({{"emi/bin/area001.emi/sub/0.bin", ToBytes("x")}}), kArchivePath,
               VirtualEmiErrorCode::InvalidOverlay, ClassifyByType());
    expect_err(MakeVfs({{"emi/bin/area001.emi/3.bin", ToBytes("x")}}), kArchivePath,
               VirtualEmiErrorCode::InvalidOverlay, ClassifyByType());
    expect_err(Vfs{}, "../area.emi", VirtualEmiErrorCode::InvalidPath, ClassifyByType());
    expect_err(MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("x")}}), kArchivePath,
               VirtualEmiErrorCode::InvalidArgument, EmiSlotClassifier{});
    expect_err(MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("x")}}), kArchivePath,
               VirtualEmiErrorCode::InvalidArgument,
               [](usize, const EmiEntry&) { return static_cast<EmiSlotKind>(0x7f); });
    Vfs broken;
    broken.Add(std::make_shared<BrokenMount>());
    expect_err(broken, kArchivePath, VirtualEmiErrorCode::IoFailed, ClassifyByType());
}

TEST_CASE("virtual_emi: rejects ambiguous overlays, bad sizes, and budget overflows atomically") {
    const auto original = MakeArchive();
    auto archive = MakeArchive();
    const auto expect_err = [&](const Vfs& files, std::string_view path, VirtualEmiErrorCode code,
                                const EmiSlotClassifier& classify, const VirtualEmiOptions& opts = {}) {
        CheckError(ResolveVirtualEmi(archive, files, path, classify, opts), code);
        CheckArchiveEqual(archive, original);
    };

    expect_err(MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("a")}, {"emi/bin/area001.emi/00.bin", ToBytes("b")}}),
               kArchivePath, VirtualEmiErrorCode::AmbiguousOverlay, ClassifyByType());
    Vfs conflict;
    conflict.Add(MemoryMount({{"emi/bin/area001.emi/0.bin", ToBytes("a")}}), 1);
    conflict.Add(MemoryMount({{"emi/bin/area001.emi/0.bin", ToBytes("b")}}), 1);
    expect_err(conflict, kArchivePath, VirtualEmiErrorCode::AmbiguousOverlay, ClassifyByType());

    for (const u64 huge : {u64{512} * 1024 * 1024, u64{1} << 32}) {
        auto m = std::make_shared<SyntheticSizeMount>(huge, 0, true);
        Vfs vfs;
        vfs.Add(m);
        expect_err(vfs, kArchivePath, VirtualEmiErrorCode::OversizeOverlay, ClassifyByType());
        CHECK(m->open_calls == 0);
    }
    {
        auto m = std::make_shared<SyntheticSizeMount>(2048, 0, true);
        Vfs vfs;
        vfs.Add(m);
        VirtualEmiOptions opts;
        opts.max_overlay_bytes = 1024;
        expect_err(vfs, kArchivePath, VirtualEmiErrorCode::OversizeOverlay, ClassifyByType(), opts);
        CHECK(m->open_calls == 0);
    }
    for (const auto& [declared, actual] : {std::pair<u64, u64>{4, 8}, std::pair<u64, u64>{8, 4}}) {
        auto m = std::make_shared<SyntheticSizeMount>(declared, actual, false);
        Vfs vfs;
        vfs.Add(m);
        expect_err(vfs, kArchivePath, VirtualEmiErrorCode::IoFailed, ClassifyByType());
        CHECK(m->Reads() == 0);
    }

    const auto multi =
        MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("abc")}, {"emi/bin/area001.emi/2.bin", ToBytes("de")}});
    VirtualEmiOptions per_slot;
    per_slot.max_overlay_bytes = 2;
    expect_err(multi, kArchivePath, VirtualEmiErrorCode::OversizeOverlay, ClassifyByType(), per_slot);
    VirtualEmiOptions total;
    total.max_total_overlay_bytes = 4;
    expect_err(multi, kArchivePath, VirtualEmiErrorCode::OversizeOverlay, ClassifyByType(), total);
    VirtualEmiOptions exact;
    exact.max_total_overlay_bytes = 5;
    const auto ok = ResolveVirtualEmi(archive, multi, kArchivePath, ClassifyByType(), exact);
    REQUIRE(ok.has_value());
    CHECK(ok->entries[0].payload == ToBytes("abc"));
    CHECK(ok->entries[2].payload == ToBytes("de"));
    CheckEntryEqual(ok->entries[1], original.entries[1]);
}
