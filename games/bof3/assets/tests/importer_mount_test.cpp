#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/import/bof3_asset_extractor.hpp>
#include <bof3/assets/import/disc_mount.hpp>
#include <bof3/assets/import/retail_adapter.hpp>
#include <bof3/assets/import/streams.hpp>
#include <bof3/assets/import/virtual_emi.hpp>
#include <bof3/assets/schema/types.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/vfs.hpp>

#include "../import/ui_assets_internal.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <doctest/doctest.h>
#include <expected>
#include <filesystem>
#include <fixtures/test_helpers.hpp>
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
using fixtures::ToBytes;
using fixtures::ToText;
using fixtures::WriteBinaryFile;
using fixtures::WriteTextFile;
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

std::string ReadAll(const Mount& mount, std::string_view path) {
    auto src = mount.Open(path);
    if (!src) return "<error>";
    std::string out(static_cast<usize>((*src)->size()), '\0');
    const auto got = (*src)->ReadAt(0, std::as_writable_bytes(std::span(out)));
    return got && *got == out.size() ? out : "<short>";
}

u32 FirstWord(std::span<const byte> payload) {
    u32 v = 0;
    for (usize i = 0; i < payload.size() && i < 4; ++i) v |= std::to_integer<u32>(payload[i]) << (i * 8);
    return v;
}

struct IsoNode {
    std::string name;
    bool dir = false;
    std::string bytes;
    std::vector<IsoNode> children;
    u32 lba = 0;
};

void InsertIsoFile(IsoNode& root, std::string_view path, std::string bytes) {
    const usize slash = path.find('/');
    if (slash == std::string_view::npos) {
        root.children.push_back({std::string(path), false, std::move(bytes), {}, 0});
        return;
    }
    const auto dir_name = path.substr(0, slash);
    IsoNode* sub = nullptr;
    for (auto& c : root.children)
        if (c.dir && c.name == dir_name) sub = &c;
    if (!sub) {
        root.children.push_back({std::string(dir_name), true, {}, {}, 0});
        sub = &root.children.back();
    }
    InsertIsoFile(*sub, path.substr(slash + 1), std::move(bytes));
}

u32 AssignIsoLbas(IsoNode& node, u32 next_lba) {
    for (auto& c : node.children) {
        if (c.dir) {
            c.lba = next_lba++;
            next_lba = AssignIsoLbas(c, next_lba);
        } else {
            const u32 sectors = static_cast<u32>((c.bytes.size() + kSectorBytes - 1u) / kSectorBytes);
            c.lba = sectors == 0u ? 0u : next_lba;
            next_lba += sectors;
        }
    }
    return next_lba;
}

void WriteIsoDir(std::vector<byte>& iso, const IsoNode& node) {
    usize cur = static_cast<usize>(node.lba) * kSectorBytes;
    for (const auto& c : node.children) {
        std::string name = c.name;
        for (char& ch : name) ch = static_cast<char>(std::toupper(static_cast<u8>(ch)));
        if (!c.dir) name += ";1";
        const usize rec_len = (33u + name.size() + 1u) & ~usize{1u};
        iso[cur] = static_cast<byte>(rec_len);
        StoreLe<u32>(iso.data() + cur + 2u, c.lba);
        StoreLe<u32>(iso.data() + cur + 10u, c.dir ? static_cast<u32>(kSectorBytes) : static_cast<u32>(c.bytes.size()));
        iso[cur + 25u] = c.dir ? byte{0x02} : byte{0x00};
        iso[cur + 32u] = static_cast<byte>(name.size());
        std::memcpy(iso.data() + cur + 33u, name.data(), name.size());
        cur += rec_len;
        if (c.dir)
            WriteIsoDir(iso, c);
        else if (!c.bytes.empty())
            std::memcpy(iso.data() + static_cast<usize>(c.lba) * kSectorBytes, c.bytes.data(), c.bytes.size());
    }
}

std::vector<byte> MakeLogicalIso(std::initializer_list<std::pair<std::string_view, std::string_view>> files) {
    IsoNode root{"", true, {}, {}, 17u};
    for (const auto& [p, b] : files) InsertIsoFile(root, p, std::string(b));
    const u32 sectors = std::max<u32>(AssignIsoLbas(root, 18u), 19u);
    std::vector<byte> iso(static_cast<usize>(sectors) * kSectorBytes, byte{0});
    const usize pvd = 16u * kSectorBytes;
    iso[pvd] = iso[pvd + 6u] = byte{0x01};
    std::memcpy(iso.data() + pvd + 1u, "CD001", 5u);
    StoreLe<u32>(iso.data() + pvd + 158u, 17u);
    StoreLe<u32>(iso.data() + pvd + 166u, static_cast<u32>(kSectorBytes));
    WriteIsoDir(iso, root);
    return iso;
}

enum class IsoLayout : u8 { Cooked2048, Mode22352, Mode22336 };

std::vector<byte> WrapIso(const std::vector<byte>& logical, IsoLayout layout) {
    if (layout == IsoLayout::Cooked2048) return logical;
    constexpr std::array<byte, 12> kSync = {byte{0},    byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
                                            byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0}};
    constexpr std::array<byte, 8> kSub = {byte{0}, byte{0}, byte{0x08}, byte{0x01},
                                          byte{0}, byte{0}, byte{0x08}, byte{0x01}};
    const u32 stride = layout == IsoLayout::Mode22352 ? 2352u : 2336u;
    const u32 off = layout == IsoLayout::Mode22352 ? 24u : 8u;
    const usize sectors = logical.size() / kSectorBytes;
    std::vector<byte> out(sectors * stride, byte{0});
    for (usize i = 0; i < sectors; ++i) {
        byte* d = out.data() + i * stride;
        if (layout == IsoLayout::Mode22352) std::memcpy(d, kSync.data(), kSync.size());
        std::memcpy(d + off - 8u, kSub.data(), kSub.size());
        std::memcpy(d + off, logical.data() + i * kSectorBytes, kSectorBytes);
    }
    return out;
}

EmiArchive MakeArchive() {
    using namespace bof3::assets::formats;
    EmiArchive a;
    a.version = 0x76543210;
    a.magic = {byte{'M'}, byte{'A'}, byte{'T'}, byte{'H'}, byte{'_'}, byte{'T'}, byte{'B'}, byte{'L'}};
    a.header_padding.assign(kEmiSectorSize - kEmiHeaderSize - 3 * kEmiTocEntrySize, byte{0xd7});
    a.trailing_padding.assign(kEmiSectorSize, byte{0xa5});
    auto mk = [](u32 ram, u32 w, u16 ft, u16 unk, std::vector<byte> pl, byte pad) {
        EmiEntry e{0, 0, ram, w, ft, unk, std::move(pl), {}};
        e.padding.assign(kEmiSectorSize - e.payload.size(), pad);
        return e;
    };
    a.entries = {
        mk(0x80100100, 0x11111111, 2, 0xa100, ToBytes("table"), byte{0x31}),
        mk(0x80100200, 0xdeadbeef, 1, 0xa101,
           {byte{0x27}, byte{0xbd}, byte{0xff}, byte{0xe8}, byte{0xaf}, byte{0xbf}, byte{0x00}, byte{0x1c}},
           byte{0x32}),
        mk(0x80100300, 0xcafebabe, 0, 0xa102, ToBytes("data"), byte{0x33}),
    };
    return ParseEmi(EncodeEmi(a));
}

std::shared_ptr<const Mount> MemoryMount(std::vector<NamedBytes> files) {
    auto made = MakeMemoryMount(std::move(files));
    if (!made) throw std::logic_error("test memory mount rejected");
    return *made;
}

Vfs MakeVfs(std::initializer_list<NamedBytes> files) {
    Vfs t;
    t.Add(MemoryMount(std::vector<NamedBytes>(files)));
    return t;
}

EmiSlotClassifier ClassifyByType() {
    return [](usize, const EmiEntry& e) {
        if (e.file_type == 1) return EmiSlotKind::OpaqueCode;
        return e.file_type == 2 ? EmiSlotKind::Table : EmiSlotKind::Data;
    };
}

void CheckEntryEqual(const EmiEntry& a, const EmiEntry& b, bool check_off = true) {
    if (check_off) CHECK(a.offset == b.offset);
    CHECK((a.size == b.size && a.ram_ptr == b.ram_ptr && a.first_word == b.first_word && a.file_type == b.file_type &&
           a.table_unknown == b.table_unknown && a.payload == b.payload && a.padding == b.padding));
}

void CheckArchiveEqual(const EmiArchive& a, const EmiArchive& b) {
    CHECK((a.version == b.version && a.magic == b.magic && a.header_padding == b.header_padding &&
           a.trailing_padding == b.trailing_padding));
    REQUIRE(a.entries.size() == b.entries.size());
    for (usize i = 0; i < b.entries.size(); ++i) CheckEntryEqual(a.entries[i], b.entries[i]);
}

class BrokenMount final : public Mount {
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
    TrackedSizeSource(u64 sz, std::shared_ptr<usize> r) : m_sz(sz), m_r(std::move(r)) {}
    u64 size() const noexcept override { return m_sz; }
    std::expected<usize, io::ReadError> ReadAt(u64, std::span<byte>) const override {
        ++*m_r;
        return std::unexpected(io::ReadError::SourceFailed);
    }

private:
    u64 m_sz;
    std::shared_ptr<usize> m_r;
};

class SyntheticSizeMount final : public Mount {
public:
    SyntheticSizeMount(u64 decl, u64 src, bool fail_open = false)
        : m_decl(decl), m_src(src), m_fail_open(fail_open), m_reads(std::make_shared<usize>(0)) {}
    std::expected<EntryInfo, VfsError> Stat(std::string_view p) const override {
        if (p == "emi/bin/area001.emi") return EntryInfo{0, true};
        if (p == "emi/bin/area001.emi/0.bin") return EntryInfo{m_decl, false};
        return std::unexpected(VfsError::NotFound);
    }
    std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view p) const override {
        if (p != "emi/bin/area001.emi/0.bin") return std::unexpected(VfsError::NotFound);
        ++open_calls;
        if (m_fail_open) return std::unexpected(VfsError::Io);
        return std::make_unique<TrackedSizeSource>(m_src, m_reads);
    }
    std::expected<std::vector<DirEntry>, VfsError> List(std::string_view d) const override {
        if (d == "emi/bin/area001.emi") return std::vector<DirEntry>{{"0.bin", false}};
        return std::unexpected(VfsError::NotFound);
    }
    mutable usize open_calls = 0;
    usize Reads() const { return *m_reads; }

private:
    u64 m_decl, m_src;
    bool m_fail_open;
    std::shared_ptr<usize> m_reads;
};

} // namespace

TEST_CASE("disc mount: extracted folder, missing reader rejection, and real disc parity") {
    CHECK(MakeDiscMount(nullptr) == std::unexpected(VfsError::Io));
    CHECK(MakeDiscMount(std::make_shared<DiscCueReader>()) == std::unexpected(VfsError::Io));

    const fixtures::TemporaryDirectory temp;
    const auto root = temp.Path();
    WriteTextFile(root / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_004.22;1\n");
    WriteTextFile(root / "SLUS_004.22", "PS-X EXE");
    WriteTextFile(root / "BIN/AREA001.EMI", "field-bytes");
    WriteTextFile(root / "BIN/AREA002.EMI", "second");

    auto reader = std::make_shared<DiscCueReader>();
    REQUIRE(reader->Open(root.string()).has_value());
    auto mounted = MakeDiscMount(reader);
    REQUIRE(mounted.has_value());
    const auto& mount = **mounted;
    Vfs vfs;
    vfs.Add(*mounted);
    CHECK((mount.Stat("bin/area001.emi")->size == 11 && mount.Stat("bin")->directory &&
           vfs.Stat("BIN/AREA001.EMI;1")->size == 11));
    CHECK((ReadAll(mount, "bin/area001.emi") == "field-bytes" && ReadAll(mount, "slus_004.22") == "PS-X EXE"));
    CHECK(mount.Open("bin/missing.emi") == std::unexpected(VfsError::NotFound));
    CHECK(mount.Stat("bin/missing.emi") == std::unexpected(VfsError::NotFound));
    CHECK(mount.List("missing") == std::unexpected(VfsError::NotFound));
    const auto rl = mount.List("");
    const auto bl = mount.List("bin");
    REQUIRE((rl && bl));
    CHECK(std::ranges::find(*rl, DirEntry{"bin", true}) != rl->end());
    CHECK(std::ranges::find(*bl, DirEntry{"area001.emi", false}) != bl->end());
    reader.reset();
    CHECK((vfs.Stat("bin/area002.emi")->size == 6 && ReadAll(mount, "bin/area002.emi") == "second"));

    if (const auto disc = fixtures::GetEnvOpt("BOF3_DISC")) {
        auto r = std::make_shared<DiscCueReader>();
        REQUIRE(r->Open(*disc).has_value());
        auto m = MakeDiscMount(r);
        REQUIRE(m.has_value());
        CHECK((*m)->Stat("system.cnf")->size == r->FindFile("system.cnf")->size);
        CHECK(ReadAll(**m, "system.cnf") == ToText(*r->ReadFile("system.cnf")));
    }
}

TEST_CASE("disc source: folders, overlays, ambiguous cues, anchoring, layouts, and unicode views") {
    const fixtures::TemporaryDirectory temp;
    const auto root = temp.Path();
    WriteTextFile(root / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_004.22;1\n");
    WriteTextFile(root / "SLUS_004.22", "PS-X EXE");
    WriteTextFile(root / "BIN/AREA001.EMI", "host-bytes");
    WriteTextFile(root / "broken.cue", "not a cue file\n");
    WriteTextFile(root / "missing.cue", "FILE \"gone.bin\" BINARY\n  TRACK 01 MODE2/2352\n");

    DiscSource source;
    REQUIRE(source.Open(root.string()));
    CHECK((source.IsDirectory() && !source.HasImage() && source.ReadFile("bin/area001.emi") == ToBytes("host-bytes")));
    CHECK(DiscCueReader{}.Open(root.string()).has_value());

    fs::remove(root / "broken.cue");
    fs::remove(root / "missing.cue");
    WriteBinaryFile(root / "data.img",
                    MakeLogicalIso({{"BIN/AREA001.EMI", "ignored"}, {"BIN/OTHER.EMI", "from-image"}}));
    REQUIRE(source.Open(root.string()));
    CHECK((source.IsDirectory() && source.HasImage() && source.ReadFile("bin/area001.emi") == ToBytes("host-bytes") &&
           source.ReadFile("bin/other.emi") == ToBytes("from-image")));

    const auto ov = root / "overlay";
    WriteBinaryFile(ov / "disc.iso", MakeLogicalIso({{"SYSTEM.CNF", "image-cnf"},
                                                     {"SLUS_004.22", "PS-X EXE"},
                                                     {"BIN/FROM_IMAGE.EMI", "image-data"},
                                                     {"BIN/OVERRIDE.EMI", "image-override"}}));
    WriteTextFile(ov / "SYSTEM.CNF", "host-cnf");
    WriteTextFile(ov / "BIN/OVERRIDE.EMI", "host-override-bytes");
    REQUIRE(source.Open(ov.string()));
    CHECK((source.HasImage() && source.HasHostFiles() && source.HostPath("system.cnf").has_value() &&
           !source.HostPath("slus_004.22").has_value()));
    CHECK((source.ReadFile("system.cnf") == ToBytes("host-cnf") &&
           source.ReadFile("slus_004.22") == ToBytes("PS-X EXE") &&
           source.ReadFile("bin/override.emi") == ToBytes("host-override-bytes") &&
           source.ReadFile("bin/from_image.emi") == ToBytes("image-data")));
    DiscSource via_bin;
    REQUIRE(via_bin.Open((ov / "BIN").string()));
    CHECK((via_bin.ReadFile("bin/from_image.emi") == ToBytes("image-data") &&
           via_bin.ReadFile("bin/override.emi") == ToBytes("host-override-bytes")));

    // Cue pair, ambiguous multi/mixed images, and anchored handle across rename+replace.
    const auto iso = MakeLogicalIso({{"HELLO.TXT", "hello world"}});
    WriteBinaryFile(root / "cue_pair/track.bin", iso);
    WriteTextFile(root / "cue_pair/game.cue", "FILE \"track.bin\" BINARY\n  TRACK 01 MODE2/2352\n");
    REQUIRE(source.Open((root / "cue_pair").string()));
    CHECK(source.ReadFile("hello.txt") == ToBytes("hello world"));

    WriteBinaryFile(root / "multi/a.iso", iso);
    WriteBinaryFile(root / "multi/b.iso", iso);
    const auto multi = DiscSource{}.Open((root / "multi").string());
    CHECK((!multi && multi.error().find("multiple") != std::string::npos));
    WriteBinaryFile(root / "mixed/track.bin", iso);
    WriteBinaryFile(root / "mixed/extra.iso", iso);
    WriteTextFile(root / "mixed/game.cue", "FILE \"track.bin\" BINARY\n");
    const auto mixed = DiscSource{}.Open((root / "mixed").string());
    CHECK((!mixed && mixed.error().find("multiple") != std::string::npos));

    WriteBinaryFile(root / "disc.iso", iso);
    DiscSource anchored;
    REQUIRE(anchored.Open((root / "disc.iso").string()));
    fs::rename(root / "disc.iso", root / "moved.iso");
    WriteBinaryFile(root / "disc.iso", MakeLogicalIso({{"HELLO.TXT", "replacement"}}));
    CHECK((anchored.ReadFile("hello.txt") == ToBytes("hello world") &&
           anchored.ReadFilePrefix("hello.txt", 5u) == ToBytes("hello")));
    std::array<byte, 5> id{};
    REQUIRE(anchored.ReadImage(16u * kSectorBytes + 1u, id).has_value());
    CHECK(std::memcmp(id.data(), "CD001", 5u) == 0);

    // 2048/2352/2336 layouts, XA sectors, and unicode outliving views.
    std::string str_log("XA-SECTOR-0", 11u);
    str_log.resize(kSectorBytes, '\x11');
    const usize sec2 = str_log.size();
    str_log.append("XA-SECTOR-1", 11u);
    str_log.resize(2u * kSectorBytes, '\x22');
    const auto unicode_dir = root / u8"東京 - Café";
    std::string ucontent(kSectorBytes - 2, 'x');
    ucontent += "payload";

    constexpr struct {
        IsoLayout layout;
        const char* name;
        u32 stride;
        u32 off;
    } kLayouts[] = {
        {IsoLayout::Cooked2048, "l2048.iso", 2048, 0},
        {IsoLayout::Mode22352, "l2352.bin", 2352, 24},
        {IsoLayout::Mode22336, "l2336.bin", 2336, 8},
    };
    for (const auto& [layout, name, stride, off] : kLayouts) {
        WriteBinaryFile(root / name,
                        WrapIso(MakeLogicalIso({{"HELLO.TXT", "hello world"}, {"BIN/TEST.STR", str_log}}), layout));
        REQUIRE(source.Open((root / name).string()));
        CHECK((source.SectorSize() == stride && source.SectorDataOffset() == off &&
               source.HasRawXaSectors() == (layout != IsoLayout::Cooked2048)));
        usize visits = 0;
        Sectors(source, *source.FindFile("bin/test.str"), [&](ByteSpan raw) {
            REQUIRE(raw.size() == 2336u);
            CHECK(std::memcmp(raw.data() + 8u, str_log.data() + (visits == 0 ? 0u : sec2), 11u) == 0);
            ++visits;
        });
        CHECK(visits == (layout == IsoLayout::Cooked2048 ? 0u : 2u));

        WriteBinaryFile(unicode_dir / "DATA.BIN", WrapIso(MakeLogicalIso({{"BIN/TEST.EMI", ucontent}}), layout));
        WriteTextFile(unicode_dir / "read.CUE", "FILE \"data.bin\" BINARY\n  TRACK 01 MODE2/2352\n");
        auto usrc = std::make_shared<DiscSource>();
        REQUIRE(usrc->Open(core::PathToUtf8(unicode_dir / "read.CUE")));
        auto umnt = MakeDiscMount(usrc);
        auto uview = (*umnt)->Open("bin/test.emi");
        REQUIRE(uview);
        CHECK(usrc->CacheStats().entries == 0);
        umnt->reset();
        usrc.reset();
        std::array<byte, 12> out{};
        REQUIRE((*uview)->ReadAt(kSectorBytes - 2, out) == 7);
        CHECK((std::memcmp(out.data(), "payload", 7) == 0 && out[7] == byte{0}));
        CHECK((*uview)->ReadAt(ucontent.size(), out) == 0);
        CHECK((*uview)->ReadAt(ucontent.size() + 1, out) == std::unexpected(io::ReadError::OutOfRange));
    }

    for (const auto& [layout, name] :
         {std::pair{IsoLayout::Mode22352, "host_2352"}, std::pair{IsoLayout::Mode22336, "host_2336"}}) {
        const fs::path folder = root / name;
        WriteTextFile(folder / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_004.22;1\n");
        WriteTextFile(folder / "SLUS_004.22", "PS-X EXE");
        WriteBinaryFile(folder / "BIN/TEST.STR", WrapIso(ToBytes(str_log), layout));
        REQUIRE(source.Open(folder.string()));
        usize visits = 0;
        Sectors(source, *source.FindFile("bin/test.str"), [&](ByteSpan raw) {
            CHECK(std::memcmp(raw.data() + 8u, str_log.data() + (visits == 0 ? 0u : sec2), 11u) == 0);
            ++visits;
        });
        CHECK(visits == 2u);
    }
}

TEST_CASE("disc index corruption, async reopen safety, and bulk sector reads") {
    const fixtures::TemporaryDirectory temp;
    const auto root = temp.Path();
    const auto valid = MakeLogicalIso({{"BIN/HELLO.TXT", "intact"}});
    WriteBinaryFile(root / "ok.iso", valid);
    DiscSource source;
    REQUIRE(source.Open((root / "ok.iso").string()));
    for (u32 c = 0; c < 4; ++c) {
        auto img = valid;
        constexpr usize kDir = 17 * kSectorBytes;
        if (c == 0)
            StoreLe<u32>(img.data() + kDir + 2, 17);
        else if (c == 1)
            StoreLe<u32>(img.data() + kDir + 10, 0xffffffffu);
        else if (c == 2)
            img[kDir + 32] = byte{255};
        else
            StoreLe<u32>(img.data() + 18 * kSectorBytes + 2, 100);
        WriteBinaryFile(root / "bad.iso", img);
        CHECK_FALSE(source.Open((root / "bad.iso").string()));
        CHECK(source.ReadFile("bin/hello.txt") == ToBytes("intact"));
    }

    WriteBinaryFile(root / "first.iso", MakeLogicalIso({{"PAYLOAD", "before"}}));
    WriteBinaryFile(root / "second.iso", MakeLogicalIso({{"PAYLOAD", "after"}}));
    auto reader = std::make_shared<DiscSource>();
    reader->SetCacheBudget(3, 128);
    REQUIRE(reader->Open((root / "first.iso").string()));
    const auto mounted = MakeDiscMount(reader);
    core::JobSystem jobs(1);
    std::promise<void> release;
    std::promise<std::string> res;
    auto ready = release.get_future().share();
    jobs.SubmitAsync([ready](u32) { ready.wait(); });
    reader->ReadFileAsync("payload", jobs, [&](const auto& bytes) { res.set_value(bytes ? ToText(*bytes) : ""); });
    const auto reopened = reader->Open((root / "second.iso").string());
    release.set_value();
    REQUIRE(reopened);
    CHECK((res.get_future().get() == "before" && ReadAll(**mounted, "payload") == "before" &&
           reader->ReadFile("payload") == ToBytes("after") && reader->CacheStats().max_entries == 3 &&
           reader->CacheStats().max_bytes == 128));

    constexpr usize kPayloadBytes = 2u * 1024u * 1024u + 3u * kSectorBytes + 137u;
    std::string payload(kPayloadBytes, '\0');
    for (usize i = 0; i < kPayloadBytes; ++i) payload[i] = static_cast<char>((i * 131u + 17u) & 0xFFu);
    constexpr usize kStreamSectors = 1000u;
    std::string str_log(kStreamSectors * kSectorBytes, '\0');
    for (usize s = 0; s < kStreamSectors; ++s) {
        str_log[s * kSectorBytes] = static_cast<char>(s & 0xFFu);
        str_log[s * kSectorBytes + 1u] = static_cast<char>((s >> 8u) & 0xFFu);
        str_log[s * kSectorBytes + kSectorBytes - 1u] = static_cast<char>((s * 37u) & 0xFFu);
    }
    const auto bulk_iso = MakeLogicalIso({{"BIN/BULK.EMI", payload}, {"BIN/BULK.STR", str_log}});
    for (const auto& [layout, fname] :
         {std::pair{IsoLayout::Cooked2048, "b2048.iso"}, std::pair{IsoLayout::Mode22336, "b2336.bin"},
          std::pair{IsoLayout::Mode22352, "b2352.bin"}}) {
        WriteBinaryFile(root / fname, WrapIso(bulk_iso, layout));
        auto s = std::make_shared<DiscSource>();
        REQUIRE(s->Open((root / fname).string()));
        CHECK(std::memcmp(s->ReadFile("bin/bulk.emi")->data(), payload.data(), payload.size()) == 0);
        CHECK(std::memcmp(s->ReadFilePrefix("bin/bulk.emi", kSectorBytes + 55u)->data(), payload.data(),
                          kSectorBytes + 55u) == 0);
        auto view = (*MakeDiscMount(s))->Open("bin/bulk.emi");
        for (const auto& [off, req] : std::array<std::pair<u64, usize>, 5>{{{0u, 1u},
                                                                            {kSectorBytes - 13u, 29u},
                                                                            {137u, 5u * kSectorBytes + 503u},
                                                                            {2000u, payload.size() - 2000u},
                                                                            {payload.size() - 17u, 100u}}}) {
            std::vector<byte> buf(req, byte{0xCC});
            const usize exp = static_cast<usize>(std::min<u64>(req, payload.size() - off));
            REQUIRE((*view)->ReadAt(off, buf) == exp);
            CHECK(std::memcmp(buf.data(), payload.data() + off, exp) == 0);
        }
        if (layout == IsoLayout::Cooked2048) continue;
        usize visited = 0u;
        Sectors(*s, *s->FindFile("bin/bulk.str"), [&](ByteSpan raw) {
            CHECK((std::to_integer<u8>(raw[8]) == static_cast<u8>(visited & 0xFFu) &&
                   std::to_integer<u8>(raw[9]) == static_cast<u8>((visited >> 8u) & 0xFFu) &&
                   std::to_integer<u8>(raw[8u + kSectorBytes - 1u]) == static_cast<u8>((visited * 37u) & 0xFFu)));
            ++visited;
        });
        CHECK(visited == kStreamSectors);
        const auto sv = s->OpenStream("bin/bulk.str");
        std::vector<byte> big(2336u * 950u + 123u);
        REQUIRE((*sv)->ReadAt(2336u * 5u + 1999u, big) == big.size());
        const usize s910 = (2336u - 1999u) + (904u * 2336u) + 8u;
        CHECK((std::to_integer<u8>(big[s910]) == static_cast<u8>(910u & 0xFFu) &&
               std::to_integer<u8>(big[s910 + 1u]) == static_cast<u8>((910u >> 8u) & 0xFFu) &&
               std::to_integer<u8>(big[s910 + kSectorBytes - 1u]) == static_cast<u8>((910u * 37u) & 0xFFu)));
        std::vector<byte> sbuf(str_log.size() - 333u);
        REQUIRE((*s->OpenFile("bin/bulk.str"))->ReadAt(333u, sbuf) == sbuf.size());
        CHECK(std::memcmp(sbuf.data(), str_log.data() + 333u, sbuf.size()) == 0);
    }
}

TEST_CASE("virtual_emi: overlays, fixed layout, and atomic rejection of invalid/oversize/ambiguous inputs") {
    const auto original = MakeArchive();
    auto archive = MakeArchive();
    const auto orig_bytes = bof3::assets::formats::EncodeEmi(original);

    CheckArchiveEqual(*ResolveVirtualEmi(archive, Vfs{}, kArchivePath, ClassifyByType()), original);

    const auto sparse = ResolveVirtualEmi(archive, MakeVfs({{"EMI/BIN/AREA001.EMI/0.BIN", ToBytes("new!!")}}),
                                          "BIN\\Area001.emi", ClassifyByType());
    REQUIRE(sparse.has_value());
    CHECK((sparse->entries[0].payload == ToBytes("new!!") &&
           sparse->entries[0].first_word == FirstWord(ToBytes("new!!"))));
    CheckEntryEqual(sparse->entries[1], original.entries[1]);
    CheckEntryEqual(sparse->entries[2], original.entries[2]);
    const auto res_bytes = bof3::assets::formats::EncodeEmi(*sparse);
    for (usize i = 0; i < orig_bytes.size(); ++i) {
        const bool p = i >= original.entries[0].offset && i < original.entries[0].offset + 5u;
        const bool w = i >= bof3::assets::formats::kEmiHeaderSize + 8 && i < bof3::assets::formats::kEmiHeaderSize + 12;
        if (!p && !w) REQUIRE(res_bytes[i] == orig_bytes[i]);
    }

    std::vector<byte> wide(bof3::assets::formats::kEmiSectorSize + 2, byte{0x44});
    const auto resized = ResolveVirtualEmi(
        archive, MakeVfs({{"emi/bin/area001.emi/0.bin", wide}, {"emi/bin/area001.emi/2.bin", ToBytes("resized-data")}}),
        kArchivePath, ClassifyByType());
    REQUIRE(resized.has_value());
    CHECK((resized->entries[0].payload == wide && resized->entries[0].first_word == 0x44444444 &&
           resized->entries[2].payload == ToBytes("resized-data")));
    CHECK(bof3::assets::formats::ParseEmi(bof3::assets::formats::EncodeEmi(*resized)).entries[1].offset ==
          3 * bof3::assets::formats::kEmiSectorSize);

    VirtualEmiOptions fixed{.layout = EmiLayout::Fixed};
    REQUIRE(ResolveVirtualEmi(archive, MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("new!!")}}), kArchivePath,
                              ClassifyByType(), fixed)
                .has_value());

    auto expect_err = [&](const Vfs& vfs, std::string_view p, VirtualEmiErrorCode code, const EmiSlotClassifier& cls,
                          const VirtualEmiOptions& opts = {}) {
        const auto r = ResolveVirtualEmi(archive, vfs, p, cls, opts);
        REQUIRE_FALSE(r.has_value());
        CHECK((r.error().code == code && !r.error().message.empty()));
        CheckArchiveEqual(archive, original);
    };
    expect_err(MakeVfs({{"emi/bin/area001.emi/2.bin", ToBytes("resized-data")}}), kArchivePath,
               VirtualEmiErrorCode::InvalidOverlay, ClassifyByType(), fixed);
    expect_err(
        MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("valid")}, {"emi/bin/area001.emi/1.bin", ToBytes("code!")}}),
        kArchivePath, VirtualEmiErrorCode::NotReplaceable, ClassifyByType());
    for (const char* bad : {"emi/bin/area001.emi/0.txt", "emi/bin/area001.emi/slot.bin",
                            "emi/bin/area001.emi/sub/0.bin", "emi/bin/area001.emi/3.bin"})
        expect_err(MakeVfs({{bad, ToBytes("x")}}), kArchivePath, VirtualEmiErrorCode::InvalidOverlay, ClassifyByType());
    expect_err(Vfs{}, "../area.emi", VirtualEmiErrorCode::InvalidPath, ClassifyByType());
    expect_err(MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("x")}}), kArchivePath,
               VirtualEmiErrorCode::InvalidArgument, EmiSlotClassifier{});
    expect_err(MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("x")}}), kArchivePath,
               VirtualEmiErrorCode::InvalidArgument,
               [](usize, const EmiEntry&) { return static_cast<EmiSlotKind>(0x7f); });
    Vfs broken;
    broken.Add(std::make_shared<BrokenMount>());
    expect_err(broken, kArchivePath, VirtualEmiErrorCode::IoFailed, ClassifyByType());

    expect_err(MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("a")}, {"emi/bin/area001.emi/00.bin", ToBytes("b")}}),
               kArchivePath, VirtualEmiErrorCode::AmbiguousOverlay, ClassifyByType());
    Vfs conflict;
    conflict.Add(MemoryMount({{"emi/bin/area001.emi/0.bin", ToBytes("a")}}), 1);
    conflict.Add(MemoryMount({{"emi/bin/area001.emi/0.bin", ToBytes("b")}}), 1);
    expect_err(conflict, kArchivePath, VirtualEmiErrorCode::AmbiguousOverlay, ClassifyByType());

    for (const u64 huge : {u64{512} * 1024 * 1024, u64{1} << 32}) {
        auto m = std::make_shared<SyntheticSizeMount>(huge, 0, true);
        Vfs v;
        v.Add(m);
        expect_err(v, kArchivePath, VirtualEmiErrorCode::OversizeOverlay, ClassifyByType());
        CHECK(m->open_calls == 0);
    }
    {
        auto m = std::make_shared<SyntheticSizeMount>(2048, 0, true);
        Vfs v;
        v.Add(m);
        VirtualEmiOptions opts;
        opts.max_overlay_bytes = 1024;
        expect_err(v, kArchivePath, VirtualEmiErrorCode::OversizeOverlay, ClassifyByType(), opts);
        CHECK(m->open_calls == 0);
    }
    for (const auto& [d, a] : {std::pair<u64, u64>{4, 8}, std::pair<u64, u64>{8, 4}}) {
        auto m = std::make_shared<SyntheticSizeMount>(d, a, false);
        Vfs v;
        v.Add(m);
        expect_err(v, kArchivePath, VirtualEmiErrorCode::IoFailed, ClassifyByType());
        CHECK(m->Reads() == 0);
    }

    const auto multi =
        MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("abc")}, {"emi/bin/area001.emi/2.bin", ToBytes("de")}});
    VirtualEmiOptions per_slot;
    VirtualEmiOptions total;
    VirtualEmiOptions exact;
    per_slot.max_overlay_bytes = 2;
    total.max_total_overlay_bytes = 4;
    exact.max_total_overlay_bytes = 5;
    expect_err(multi, kArchivePath, VirtualEmiErrorCode::OversizeOverlay, ClassifyByType(), per_slot);
    expect_err(multi, kArchivePath, VirtualEmiErrorCode::OversizeOverlay, ClassifyByType(), total);
    const auto ok = ResolveVirtualEmi(archive, multi, kArchivePath, ClassifyByType(), exact);
    REQUIRE(ok.has_value());
    CHECK((ok->entries[0].payload == ToBytes("abc") && ok->entries[2].payload == ToBytes("de")));
    CheckEntryEqual(ok->entries[1], original.entries[1]);
}

TEST_CASE("ui_assets: canonical retail portrait slots and row-1/row-2 CLUT banks") {
    using namespace bof3::assets::import::ui_assets;

    // Verify full 12-entry retail table against bof3-decomp g_MenuPortraitAtlas.
    CHECK(kRetailPortraitAtlas[0] == PortraitAtlasEntry{3u, 11u, PortraitPaletteBank::FaceRow2});
    CHECK(kRetailPortraitAtlas[1] == PortraitAtlasEntry{7u, 15u, PortraitPaletteBank::FaceRow2});
    CHECK(kRetailPortraitAtlas[2] == PortraitAtlasEntry{2u, 2u, PortraitPaletteBank::FaceRow2});
    CHECK(kRetailPortraitAtlas[3] == PortraitAtlasEntry{4u, 12u, PortraitPaletteBank::FaceRow2});
    CHECK(kRetailPortraitAtlas[4] == PortraitAtlasEntry{5u, 13u, PortraitPaletteBank::FaceRow2});
    CHECK(kRetailPortraitAtlas[5] == PortraitAtlasEntry{1u, 0u, PortraitPaletteBank::FaceRow2});
    CHECK(kRetailPortraitAtlas[6] == PortraitAtlasEntry{8u, 13u, PortraitPaletteBank::FrameRow1});
    CHECK(kRetailPortraitAtlas[7] == PortraitAtlasEntry{0u, 1u, PortraitPaletteBank::FaceRow2});
    CHECK(kRetailPortraitAtlas[8] == PortraitAtlasEntry{9u, 14u, PortraitPaletteBank::FrameRow1});
    CHECK(kRetailPortraitAtlas[9] == PortraitAtlasEntry{3u, 11u, PortraitPaletteBank::FaceRow2});
    CHECK(kRetailPortraitAtlas[10] == PortraitAtlasEntry{6u, 14u, PortraitPaletteBank::FaceRow2});
    CHECK(kRetailPortraitAtlas[11] == PortraitAtlasEntry{10u, 15u, PortraitPaletteBank::FrameRow1});

    // Synthetic 240x96 4bpp sheet (60 u16 words wide x 96 rows) with nibble 1 at each slot's (0,0)
    // and distinct marker colors per (bank, clut), plus poison colors on the old broken CLUTs.
    WordGrid face_tex{};
    face_tex.width = (kFaceCols * kFaceWidth) / 4u;
    face_tex.height = 2u * kFaceHeight;
    face_tex.words.assign(usize{face_tex.width} * face_tex.height, u16{0u});
    for (u32 slot = 0u; slot < 12u; ++slot) {
        const u32 x = (slot % kFaceCols) * kFaceWidth;
        const u32 y = (slot / kFaceCols) * kFaceHeight;
        face_tex.words[usize{y} * face_tex.width + (x / 4u)] = u16{1u};
    }

    constexpr auto pack_rgb555 = [](u16 r5, u16 g5, u16 b5) -> u16 {
        return static_cast<u16>((r5 & 31u) | ((g5 & 31u) << 5u) | ((b5 & 31u) << 10u));
    };
    constexpr u16 kPoison = pack_rgb555(31u, 0u, 31u);
    std::vector<u16> frame_palette(256u, kPoison);
    std::vector<u16> face_palette(256u, kPoison);

    auto set_clut = [&](PortraitPaletteBank bank, u32 clut, u16 rgb555) {
        auto& pal = bank == PortraitPaletteBank::FrameRow1 ? frame_palette : face_palette;
        pal[clut * 16u + 1u] = rgb555;
    };

    // Assign unique non-poison RGB555 markers to every canonical (bank, clut) pair.
    const std::array<u16, 12> kExpectedRgb555{{
        pack_rgb555(2u, 28u, 26u),  // 0: Ryu young  (FaceRow2:11)
        pack_rgb555(30u, 24u, 8u),  // 1: Nina young (FaceRow2:15)
        pack_rgb555(24u, 14u, 6u),  // 2: Garr       (FaceRow2:2)
        pack_rgb555(16u, 12u, 28u), // 3: Teepo      (FaceRow2:12)
        pack_rgb555(28u, 22u, 4u),  // 4: Rei        (FaceRow2:13)
        pack_rgb555(28u, 8u, 16u),  // 5: Momo       (FaceRow2:0)
        pack_rgb555(26u, 16u, 12u), // 6: Peco       (FrameRow1:13)
        pack_rgb555(4u, 26u, 24u),  // 7: Adult Ryu  (FaceRow2:1)
        pack_rgb555(28u, 20u, 6u),  // 8: Adult Nina (FrameRow1:14)
        pack_rgb555(2u, 28u, 26u),  // 9: Pajamas    (FaceRow2:11, shares Ryu young)
        pack_rgb555(8u, 14u, 30u),  // 10: Whelp     (FaceRow2:14)
        pack_rgb555(26u, 20u, 2u),  // 11: Alt Rei   (FrameRow1:15)
    }};
    for (usize i = 0u; i < kRetailPortraitAtlas.size(); ++i) {
        set_clut(kRetailPortraitAtlas[i].bank, kRetailPortraitAtlas[i].clut_index, kExpectedRgb555[i]);
    }
    // Explicitly poison the old broken FaceRow2 CLUTs (Garr=10, Momo=1 is Adult Ryu so verify Momo!=Adult Ryu).
    face_palette[10u * 16u + 1u] = kPoison;

    auto rgb555_to_rgba = [](u16 c) {
        std::array<byte, 4> px{};
        WriteRgb555Rgba(px, 0u, c);
        return px;
    };
    const auto poison_px = rgb555_to_rgba(kPoison);

    for (usize i = 0u; i < kRetailPortraitAtlas.size(); ++i) {
        const auto img = DecodePortrait(face_tex, frame_palette, face_palette, kRetailPortraitAtlas[i]);
        REQUIRE(img.width == kFaceWidth);
        REQUIRE(img.height == kFaceHeight);
        REQUIRE(img.rgba.size() == usize{kFaceWidth} * kFaceHeight * kRgbaBytesPerPixel);
        const auto expected_px = rgb555_to_rgba(kExpectedRgb555[i]);
        CHECK(std::equal(expected_px.begin(), expected_px.end(), img.rgba.begin()));
        CHECK_FALSE(std::equal(poison_px.begin(), poison_px.end(), img.rgba.begin()));
    }

    // Confirm Peco (party[5]) decodes from FrameRow1:13 and NOT FaceRow2:14 (Whelp).
    const auto peco_img = DecodePortrait(face_tex, frame_palette, face_palette, kPartyPortraitAtlas[5]);
    const auto whelp_px = rgb555_to_rgba(kExpectedRgb555[10]);
    CHECK_FALSE(std::equal(whelp_px.begin(), whelp_px.end(), peco_img.rgba.begin()));

    // Confirm Momo (party[4]) decodes from FaceRow2:0 and NOT FaceRow2:1 (Adult Ryu).
    const auto momo_img = DecodePortrait(face_tex, frame_palette, face_palette, kPartyPortraitAtlas[4]);
    const auto adult_ryu_px = rgb555_to_rgba(kExpectedRgb555[7]);
    CHECK_FALSE(std::equal(adult_ryu_px.begin(), adult_ryu_px.end(), momo_img.rgba.begin()));
}
