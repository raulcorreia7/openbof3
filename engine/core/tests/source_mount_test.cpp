#include <engine/core/bytes.hpp>
#include <engine/core/fs/source_mount.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/iso/mount.hpp>
#include <engine/core/types.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace core;
using io::Vfs;
using io::VfsError;
using platform::kIsoSectorBytes;
using platform::kMode2SectorBytes;
using platform::kRawSectorBytes;

void WriteTextFile(const fs::path& path, std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

void WriteBinaryFile(const fs::path& path, ByteSpan bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    if (!bytes.empty()) {
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
}

std::string ReadAllMount(const io::Mount& mount, std::string_view path) {
    auto src = mount.Open(path);
    if (!src) return "<error>";
    std::string out(static_cast<usize>((*src)->size()), '\0');
    const auto read = (*src)->ReadAt(0u, std::as_writable_bytes(std::span{out}));
    return (read && *read == out.size()) ? out : "<short>";
}

std::string ReadAllVfs(const Vfs& vfs, std::string_view path) {
    auto src = vfs.Open(path);
    if (!src) return "<error>";
    std::string out(static_cast<usize>((*src)->size()), '\0');
    const auto read = (*src)->ReadAt(0u, std::as_writable_bytes(std::span{out}));
    return (read && *read == out.size()) ? out : "<short>";
}

struct SyntheticEntry {
    std::string path;
    std::string bytes;
    bool mode2_xa = false;
};

struct IsoNode {
    std::string name;
    bool directory = false;
    bool mode2_xa = false;
    std::string bytes;
    std::vector<IsoNode> children;
    u32 lba = 0u;
};

IsoNode& EnsureDir(IsoNode& parent, std::string_view name) {
    for (auto& child : parent.children) {
        if (child.directory && child.name == name) return child;
    }
    IsoNode created{};
    created.name = std::string(name);
    created.directory = true;
    parent.children.push_back(std::move(created));
    return parent.children.back();
}

void InsertNode(IsoNode& root, std::string_view path, std::string bytes, bool mode2_xa) {
    const usize slash = path.find('/');
    if (slash == std::string_view::npos) {
        IsoNode file{};
        file.name = std::string(path);
        file.bytes = std::move(bytes);
        file.mode2_xa = mode2_xa;
        root.children.push_back(std::move(file));
        return;
    }
    InsertNode(EnsureDir(root, path.substr(0u, slash)), path.substr(slash + 1u), std::move(bytes), mode2_xa);
}

u32 AssignLbas(IsoNode& node, u32 next_lba) {
    for (auto& child : node.children) {
        if (child.directory) {
            child.lba = next_lba++;
            next_lba = AssignLbas(child, next_lba);
        } else {
            const u32 sectors = static_cast<u32>((child.bytes.size() + kIsoSectorBytes - 1u) / kIsoSectorBytes);
            child.lba = sectors == 0u ? 0u : next_lba;
            next_lba += sectors;
        }
    }
    return next_lba;
}

void PutLe32(std::vector<byte>& buf, usize off, u32 val) {
    buf[off] = static_cast<byte>(val & 0xFFu);
    buf[off + 1u] = static_cast<byte>((val >> 8u) & 0xFFu);
    buf[off + 2u] = static_cast<byte>((val >> 16u) & 0xFFu);
    buf[off + 3u] = static_cast<byte>((val >> 24u) & 0xFFu);
}

void WriteDirTree(std::vector<byte>& iso, const IsoNode& node, std::vector<bool>& mode2_sectors) {
    usize cursor = static_cast<usize>(node.lba) * kIsoSectorBytes;
    for (const auto& child : node.children) {
        std::string name = child.name;
        for (char& ch : name) ch = static_cast<char>(std::toupper(static_cast<u8>(ch)));
        if (!child.directory) name += ";1";
        const usize pad = (name.size() & 1u) == 0u ? 1u : 0u;
        const usize xa_su = child.mode2_xa ? 14u : 0u;
        const usize rec_len = 33u + name.size() + pad + xa_su;
        iso[cursor] = static_cast<byte>(rec_len);
        PutLe32(iso, cursor + 2u, child.lba);
        PutLe32(iso, cursor + 10u,
                child.directory ? static_cast<u32>(kIsoSectorBytes) : static_cast<u32>(child.bytes.size()));
        iso[cursor + 25u] = child.directory ? byte{0x02} : byte{0x00};
        iso[cursor + 32u] = static_cast<byte>(name.size());
        std::memcpy(iso.data() + cursor + 33u, name.data(), name.size());
        if (child.mode2_xa) {
            const usize su = cursor + 33u + name.size() + pad;
            // Big-endian XA attributes: Form-2 (0x1000) | Interleaved (0x2000)
            iso[su + 4u] = byte{0x30};
            iso[su + 5u] = byte{0x00};
            iso[su + 6u] = byte{'X'};
            iso[su + 7u] = byte{'A'};
        }
        cursor += rec_len;
        if (child.directory) {
            WriteDirTree(iso, child, mode2_sectors);
        } else if (!child.bytes.empty()) {
            std::memcpy(iso.data() + static_cast<usize>(child.lba) * kIsoSectorBytes, child.bytes.data(),
                        child.bytes.size());
            if (child.mode2_xa) {
                const u32 count = static_cast<u32>((child.bytes.size() + kIsoSectorBytes - 1u) / kIsoSectorBytes);
                for (u32 s = 0u; s < count; ++s) mode2_sectors[child.lba + s] = true;
            }
        }
    }
}

enum class SectorFormat : u8 { Iso2048, Mode22336, Mode22352 };

std::vector<byte> BuildSyntheticImage(const std::vector<SyntheticEntry>& entries, SectorFormat fmt) {
    IsoNode root{};
    root.directory = true;
    root.lba = 17u;
    for (const auto& entry : entries) InsertNode(root, entry.path, entry.bytes, entry.mode2_xa);
    const u32 next = AssignLbas(root, 18u);
    const u32 sectors = std::max<u32>(next, 19u);
    std::vector<byte> logical(static_cast<usize>(sectors) * kIsoSectorBytes, byte{0});
    std::vector<bool> mode2_sectors(sectors, false);

    const usize pvd = 16u * kIsoSectorBytes;
    logical[pvd] = byte{0x01};
    std::memcpy(logical.data() + pvd + 1u, "CD001", 5u);
    logical[pvd + 6u] = byte{0x01};
    PutLe32(logical, pvd + 156u + 2u, 17u);
    PutLe32(logical, pvd + 156u + 10u, static_cast<u32>(kIsoSectorBytes));
    WriteDirTree(logical, root, mode2_sectors);

    if (fmt == SectorFormat::Iso2048) return logical;

    constexpr std::array<byte, 12> kSync = {
        byte{0x00}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
        byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x00},
    };
    const usize stride = fmt == SectorFormat::Mode22352 ? kRawSectorBytes : kMode2SectorBytes;
    const usize data_off = fmt == SectorFormat::Mode22352 ? 24u : 8u;
    std::vector<byte> out(static_cast<usize>(sectors) * stride, byte{0});
    for (usize s = 0u; s < sectors; ++s) {
        byte* dst = out.data() + s * stride;
        if (fmt == SectorFormat::Mode22352) std::memcpy(dst, kSync.data(), kSync.size());
        const byte submode = mode2_sectors[s] ? byte{0x24} : byte{0x08};
        const std::array<byte, 8> sub = {byte{0x01}, byte{0x02}, submode, byte{0x01},
                                         byte{0x01}, byte{0x02}, submode, byte{0x01}};
        std::memcpy(dst + data_off - 8u, sub.data(), sub.size());
        std::memcpy(dst + data_off, logical.data() + s * kIsoSectorBytes, kIsoSectorBytes);
    }
    return out;
}

std::vector<byte> BuildStoredZip(std::string_view name, std::string_view payload) {
    const u32 crc = Crc32(std::as_bytes(std::span{payload}));
    std::vector<byte> out;
    // Local file header
    AppendLe<u32>(out, 0x04034b50u);
    AppendLe<u16>(out, 20u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0u); // stored
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0x0021u);
    AppendLe<u32>(out, crc);
    AppendLe<u32>(out, static_cast<u32>(payload.size()));
    AppendLe<u32>(out, static_cast<u32>(payload.size()));
    AppendLe<u16>(out, static_cast<u16>(name.size()));
    AppendLe<u16>(out, 0u);
    for (char c : name) out.push_back(static_cast<byte>(c));
    for (char c : payload) out.push_back(static_cast<byte>(c));

    const u32 cd_offset = static_cast<u32>(out.size());
    // Central directory header
    AppendLe<u32>(out, 0x02014b50u);
    AppendLe<u16>(out, 20u);
    AppendLe<u16>(out, 20u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0x0021u);
    AppendLe<u32>(out, crc);
    AppendLe<u32>(out, static_cast<u32>(payload.size()));
    AppendLe<u32>(out, static_cast<u32>(payload.size()));
    AppendLe<u16>(out, static_cast<u16>(name.size()));
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0u);
    AppendLe<u32>(out, 0u);
    AppendLe<u32>(out, 0u);
    for (char c : name) out.push_back(static_cast<byte>(c));
    const u32 cd_size = static_cast<u32>(out.size()) - cd_offset;

    // EOCD
    AppendLe<u32>(out, 0x06054b50u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 1u);
    AppendLe<u16>(out, 1u);
    AppendLe<u32>(out, cd_size);
    AppendLe<u32>(out, cd_offset);
    AppendLe<u16>(out, 0u);
    return out;
}

} // namespace

TEST_CASE("platform::MakeIsoMount handles 2048/2336/2352 strides, CUE sheets, Form-1 and Mode-2 XA streams") {
    const fixtures::TemporaryDirectory temp;
    const fs::path root = temp.Path();

    std::string stream_payload(2u * kIsoSectorBytes, '\x5A');
    std::memcpy(stream_payload.data(), "STREAM-SEC0", 11u);
    std::memcpy(stream_payload.data() + kIsoSectorBytes, "STREAM-SEC1", 11u);

    const std::vector<SyntheticEntry> entries = {
        {"DATA/CONFIG.TXT", "alpha-beta", false},
        {"MEDIA/CLIP.STR", stream_payload, true},
    };

    for (const auto& [fmt, filename] : std::array<std::pair<SectorFormat, const char*>, 3>{{
             {SectorFormat::Iso2048, "disc_2048.iso"},
             {SectorFormat::Mode22336, "disc_2336.bin"},
             {SectorFormat::Mode22352, "disc_2352.bin"},
         }}) {
        const fs::path image_path = root / filename;
        WriteBinaryFile(image_path, BuildSyntheticImage(entries, fmt));

        auto mount = platform::MakeIsoMount(image_path);
        REQUIRE(mount.has_value());

        Vfs vfs;
        vfs.Add(*mount);
        CHECK(ReadAllVfs(vfs, "DATA/CONFIG.TXT;1") == "alpha-beta");
        CHECK(ReadAllVfs(vfs, "data/config.txt") == "alpha-beta");
        CHECK(vfs.Stat("data")->directory);

        auto stream_stat = vfs.Stat("media/clip.str");
        REQUIRE(stream_stat.has_value());
        if (fmt == SectorFormat::Iso2048) {
            CHECK(stream_stat->size == 2u * kIsoSectorBytes);
        } else {
            CHECK(stream_stat->size == 2u * kMode2SectorBytes);
            auto src = vfs.Open("media/clip.str");
            REQUIRE(src.has_value());
            std::array<byte, kMode2SectorBytes> sec0{};
            std::array<byte, kMode2SectorBytes> sec1{};
            REQUIRE(io::ReadExact(**src, 0u, sec0).has_value());
            REQUIRE(io::ReadExact(**src, kMode2SectorBytes, sec1).has_value());
            CHECK(sec0[2] == byte{0x24});
            CHECK(std::memcmp(sec0.data() + 8u, "STREAM-SEC0", 11u) == 0);
            CHECK(std::memcmp(sec1.data() + 8u, "STREAM-SEC1", 11u) == 0);
        }
    }

    // CUE sheet resolution (case-insensitive track filename)
    WriteTextFile(root / "image.cue", "FILE \"DISC_2352.BIN\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
    auto cue_mount = platform::MakeIsoMount(root / "image.cue");
    REQUIRE(cue_mount.has_value());
    CHECK(ReadAllMount(**cue_mount, "data/config.txt") == "alpha-beta");
}

TEST_CASE("platform::MakeSourceMount and MountSourceIntoVfs support ISO, ZIP, extracted folders, and hybrid overlays") {
    const fixtures::TemporaryDirectory temp;
    const fs::path root = temp.Path();

    // 1. Archive (.zip)
    const fs::path zip_path = root / "archive.zip";
    WriteBinaryFile(zip_path, BuildStoredZip("ASSETS/HELLO.TXT", "from-zip"));
    auto zip_mount = platform::MakeSourceMount(zip_path);
    REQUIRE(zip_mount.has_value());
    CHECK(ReadAllMount(**zip_mount, "assets/hello.txt") == "from-zip");

    // 2. Extracted folder with mixed case, ;1 suffix, and raw 2352 -> 2336 Mode-2 normalization
    const fs::path folder = root / "extracted";
    WriteTextFile(folder / "SUB/INFO.TXT;1", "folder-text");
    std::vector<byte> raw_stream(2u * kRawSectorBytes, byte{0});
    constexpr std::array<byte, 12> kSync = {
        byte{0x00}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
        byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x00},
    };
    for (usize s = 0u; s < 2u; ++s) {
        byte* dst = raw_stream.data() + s * kRawSectorBytes;
        std::memcpy(dst, kSync.data(), kSync.size());
        const std::array<byte, 8> sub = {byte{0x01}, byte{0x01}, byte{0x24}, byte{0x01},
                                         byte{0x01}, byte{0x01}, byte{0x24}, byte{0x01}};
        std::memcpy(dst + 16u, sub.data(), sub.size());
        dst[24u] = static_cast<byte>(0xA0u + s);
    }
    WriteBinaryFile(folder / "MEDIA/AUDIO.STR", raw_stream);

    auto dir_mount = platform::MakeSourceMount(folder);
    REQUIRE(dir_mount.has_value());
    Vfs dir_vfs;
    dir_vfs.Add(*dir_mount);
    CHECK(ReadAllVfs(dir_vfs, "sub/info.txt") == "folder-text");
    auto norm_stat = dir_vfs.Stat("media/audio.str");
    REQUIRE(norm_stat.has_value());
    CHECK(norm_stat->size == 2u * kMode2SectorBytes);
    auto norm_src = dir_vfs.Open("media/audio.str");
    REQUIRE(norm_src.has_value());
    std::array<byte, kMode2SectorBytes> sec{};
    REQUIRE(io::ReadExact(**norm_src, kMode2SectorBytes, sec).has_value());
    CHECK(sec[2] == byte{0x24});
    CHECK(sec[8] == byte{0xA1});

    // 3. Hybrid folder (optical image at base priority + loose files layered above it)
    const fs::path hybrid = root / "hybrid";
    WriteBinaryFile(hybrid / "base.iso", BuildSyntheticImage(
                                             {
                                                 {"DATA/BASE.TXT", "image-base", false},
                                                 {"DATA/OVERRIDE.TXT", "image-old", false},
                                             },
                                             SectorFormat::Iso2048));
    WriteTextFile(hybrid / "DATA/OVERRIDE.TXT", "loose-new");
    WriteTextFile(hybrid / "DATA/EXTRA.TXT", "loose-extra");

    Vfs hybrid_vfs;
    auto ids = platform::MountSourceIntoVfs(hybrid_vfs, hybrid, 10);
    REQUIRE(ids.has_value());
    CHECK(ids->size() == 2u);
    CHECK(ReadAllVfs(hybrid_vfs, "data/base.txt") == "image-base");
    CHECK(ReadAllVfs(hybrid_vfs, "data/override.txt") == "loose-new");
    CHECK(ReadAllVfs(hybrid_vfs, "data/extra.txt") == "loose-extra");
    CHECK(hybrid_vfs.Stat("base.iso") == std::unexpected(VfsError::NotFound));

    auto hybrid_single = platform::MakeSourceMount(hybrid);
    REQUIRE(hybrid_single.has_value());
    CHECK(ReadAllMount(**hybrid_single, "data/base.txt") == "image-base");
    CHECK(ReadAllMount(**hybrid_single, "data/override.txt") == "loose-new");
}

TEST_CASE("platform::MakeIsoMount rejects non-cue masquerading and CUE path escapes") {
    const fixtures::TemporaryDirectory temp;
    const fs::path root = temp.Path();
    const fs::path outside_iso = root / "outside/target.bin";
    const fs::path inside_dir = root / "cue_dir";
    const fs::path inside_iso = inside_dir / "disc.bin";
    const fs::path sub_iso = inside_dir / "sub/track.bin";

    const auto image_bytes = BuildSyntheticImage({{"DATA/OK.TXT", "safe", false}}, SectorFormat::Iso2048);
    WriteBinaryFile(outside_iso, image_bytes);
    WriteBinaryFile(inside_iso, image_bytes);
    WriteBinaryFile(sub_iso, image_bytes);

    // Non-.cue file <= 64 KiB containing a FILE directive must never be parsed as a CUE sheet.
    const fs::path fake_cue = inside_dir / "not_a_cue.txt";
    WriteTextFile(fake_cue, "FILE \"disc.bin\" BINARY\n  TRACK 01 MODE1/2048\n");
    CHECK(platform::MakeIsoMount(fake_cue) == std::unexpected(VfsError::Corrupt));
    CHECK(platform::ResolveCueTrackPath(fake_cue) == std::unexpected(VfsError::InvalidPath));

    // Parent traversal, absolute paths, dot segments, and empty segments must be rejected.
    const fs::path traversal_cue = inside_dir / "traversal.cue";
    WriteTextFile(traversal_cue, "FILE \"../outside/target.bin\" BINARY\n");
    CHECK(platform::MakeIsoMount(traversal_cue) == std::unexpected(VfsError::InvalidPath));
    CHECK(platform::ResolveCueTrackPath(traversal_cue) == std::unexpected(VfsError::InvalidPath));

    const fs::path abs_cue = inside_dir / "absolute.cue";
    WriteTextFile(abs_cue, "FILE \"/etc/passwd\" BINARY\n");
    CHECK(platform::MakeIsoMount(abs_cue) == std::unexpected(VfsError::InvalidPath));
    CHECK(platform::ResolveCueTrackPath(abs_cue) == std::unexpected(VfsError::InvalidPath));

    const fs::path dot_cue = inside_dir / "dot.cue";
    WriteTextFile(dot_cue, "FILE \"./disc.bin\" BINARY\n");
    CHECK(platform::MakeIsoMount(dot_cue) == std::unexpected(VfsError::InvalidPath));

    const fs::path empty_seg_cue = inside_dir / "empty_seg.cue";
    WriteTextFile(empty_seg_cue, "FILE \"sub//track.bin\" BINARY\n");
    CHECK(platform::MakeIsoMount(empty_seg_cue) == std::unexpected(VfsError::InvalidPath));

    // Symlinked track file and symlinked subdirectory inside the CUE directory must be denied.
    std::error_code ec;
    fs::create_symlink(outside_iso, inside_dir / "sym_track.bin", ec);
    if (!ec) {
        const fs::path sym_file_cue = inside_dir / "sym_file.cue";
        WriteTextFile(sym_file_cue, "FILE \"sym_track.bin\" BINARY\n");
        CHECK(platform::MakeIsoMount(sym_file_cue) == std::unexpected(VfsError::Denied));
        CHECK(platform::ResolveCueTrackPath(sym_file_cue) == std::unexpected(VfsError::Denied));
    }
    ec.clear();
    fs::create_directory_symlink(root / "outside", inside_dir / "sym_sub", ec);
    if (!ec) {
        const fs::path sym_dir_cue = inside_dir / "sym_dir.cue";
        WriteTextFile(sym_dir_cue, "FILE \"sym_sub/target.bin\" BINARY\n");
        CHECK(platform::MakeIsoMount(sym_dir_cue) == std::unexpected(VfsError::Denied));
        CHECK(platform::ResolveCueTrackPath(sym_dir_cue) == std::unexpected(VfsError::Denied));
    }

    // Legitimate relative subdirectory CUE reference with mixed case and backslashes succeeds.
    const fs::path valid_sub_cue = inside_dir / "valid_sub.cue";
    WriteTextFile(valid_sub_cue, "FILE \"SUB\\TRACK.BIN\" BINARY\n");
    auto mounted = platform::MakeIsoMount(valid_sub_cue);
    REQUIRE(mounted.has_value());
    CHECK(ReadAllMount(**mounted, "data/ok.txt") == "safe");
}
