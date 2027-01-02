#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/types.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/platform/fs/source_mount.hpp>
#include <engine/platform/fs/writable_directory.hpp>
#include <engine/platform/iso/mount.hpp>

#include "../fs/backend.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/allocation_counter.hpp>
#include <fixtures/test_helpers.hpp>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(ENGINE_PLATFORM_HAS_ZIP)
  #include <engine/core/vfs/async_vfs.hpp>
  #include <engine/platform/zip/file_mount.hpp>

  #include <zlib.h>
#endif

#if !defined(_WIN32)
  #include <csignal>
  #include <sys/resource.h>
  #include <sys/stat.h>
  #include <unistd.h>
#endif

namespace {
namespace fs = std::filesystem;
using namespace core;
using fixtures::PutLe32;
using fixtures::ReadHostFile;
using fixtures::ToText;
using fixtures::WriteBinaryFile;
using fixtures::WriteTextFile;
using io::Vfs;
using io::VfsError;
using platform::kIsoSectorBytes;
using platform::kMode2SectorBytes;
using platform::kRawSectorBytes;

std::span<const std::byte> AsBytes(std::string_view s) {
    return std::as_bytes(std::span{s});
}
std::string DiskText(const fs::path& p) {
    return ToText(ReadHostFile(p));
}
std::string ReadAll(const auto& source_like, std::string_view path) {
    auto src = source_like.Open(path);
    if (!src) return "<error>";
    std::string out(static_cast<usize>((*src)->size()), '\0');
    const auto got = (*src)->ReadAt(0u, std::as_writable_bytes(std::span{out}));
    return (got && *got == out.size()) ? out : "<short>";
}
std::string ReadRange(const io::ByteSource& src, u64 off, usize count) {
    std::string out(count, '\0');
    const auto got = src.ReadAt(off, std::as_writable_bytes(std::span{out}));
    if (!got) return "<error>";
    out.resize(*got);
    return out;
}
bool Lists(const std::expected<std::vector<io::DirEntry>, VfsError>& actual,
           std::initializer_list<std::pair<StrView, bool>> wanted) {
    return actual.has_value() && std::ranges::equal(*actual, wanted, [](const io::DirEntry& a, const auto& w) {
               return a.name == w.first && a.directory == w.second;
           });
}

constexpr std::array<byte, 12> kRawSync = {byte{0x00}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
                                           byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x00}};

struct SyntheticEntry {
    std::string path, bytes;
    bool mode2_xa = false;
};
struct IsoNode {
    std::string name{};
    bool directory = false, mode2_xa = false;
    std::string bytes{};
    std::vector<IsoNode> children{};
    u32 lba = 0u;
};

IsoNode& EnsureDir(IsoNode& parent, std::string_view name) {
    for (auto& c : parent.children)
        if (c.directory && c.name == name) return c;
    return parent.children.emplace_back(IsoNode{.name = std::string(name), .directory = true});
}
void InsertNode(IsoNode& root, std::string_view path, std::string bytes, bool mode2_xa) {
    if (const usize slash = path.find('/'); slash != std::string_view::npos)
        InsertNode(EnsureDir(root, path.substr(0u, slash)), path.substr(slash + 1u), std::move(bytes), mode2_xa);
    else
        root.children.push_back(IsoNode{.name = std::string(path), .mode2_xa = mode2_xa, .bytes = std::move(bytes)});
}
u32 AssignLbas(IsoNode& node, u32 next_lba) {
    for (auto& c : node.children) {
        if (c.directory) {
            c.lba = next_lba++;
            next_lba = AssignLbas(c, next_lba);
        } else {
            const u32 secs = static_cast<u32>((c.bytes.size() + kIsoSectorBytes - 1u) / kIsoSectorBytes);
            c.lba = secs == 0u ? 0u : next_lba;
            next_lba += secs;
        }
    }
    return next_lba;
}
void WriteDirTree(std::vector<byte>& iso, const IsoNode& node, std::vector<bool>& mode2_sectors) {
    usize cur = static_cast<usize>(node.lba) * kIsoSectorBytes;
    for (const auto& c : node.children) {
        std::string name = c.name;
        for (char& ch : name) ch = static_cast<char>(std::toupper(static_cast<u8>(ch)));
        if (!c.directory) name += ";1";
        const usize pad = (name.size() & 1u) == 0u ? 1u : 0u;
        const usize rec_len = 33u + name.size() + pad + (c.mode2_xa ? 14u : 0u);
        iso[cur] = static_cast<byte>(rec_len);
        PutLe32(iso, cur + 2u, c.lba);
        PutLe32(iso, cur + 10u, c.directory ? static_cast<u32>(kIsoSectorBytes) : static_cast<u32>(c.bytes.size()));
        iso[cur + 25u] = c.directory ? byte{0x02} : byte{0x00};
        iso[cur + 32u] = static_cast<byte>(name.size());
        std::memcpy(iso.data() + cur + 33u, name.data(), name.size());
        if (c.mode2_xa) {
            const usize su = cur + 33u + name.size() + pad;
            iso[su + 4u] = byte{0x30};
            iso[su + 6u] = byte{'X'};
            iso[su + 7u] = byte{'A'};
        }
        cur += rec_len;
        if (c.directory) {
            WriteDirTree(iso, c, mode2_sectors);
        } else if (!c.bytes.empty()) {
            std::memcpy(iso.data() + static_cast<usize>(c.lba) * kIsoSectorBytes, c.bytes.data(), c.bytes.size());
            if (c.mode2_xa)
                for (u32 s = 0u; s < (c.bytes.size() + kIsoSectorBytes - 1u) / kIsoSectorBytes; ++s)
                    mode2_sectors[c.lba + s] = true;
        }
    }
}

enum class SectorFormat : u8 { Iso2048, Mode22336, Mode22352 };
std::vector<byte> BuildSyntheticImage(const std::vector<SyntheticEntry>& entries, SectorFormat fmt) {
    IsoNode root{.directory = true, .lba = 17u};
    for (const auto& e : entries) InsertNode(root, e.path, e.bytes, e.mode2_xa);
    const u32 sectors = std::max<u32>(AssignLbas(root, 18u), 19u);
    std::vector<byte> logical(static_cast<usize>(sectors) * kIsoSectorBytes, byte{0});
    std::vector<bool> mode2_sectors(sectors, false);
    const usize pvd = 16u * kIsoSectorBytes;
    logical[pvd] = byte{0x01};
    std::memcpy(logical.data() + pvd + 1u, "CD001", 5u);
    logical[pvd + 6u] = byte{0x01};
    PutLe32(logical, pvd + 158u, 17u);
    PutLe32(logical, pvd + 166u, static_cast<u32>(kIsoSectorBytes));
    WriteDirTree(logical, root, mode2_sectors);
    if (fmt == SectorFormat::Iso2048) return logical;
    const usize stride = fmt == SectorFormat::Mode22352 ? kRawSectorBytes : kMode2SectorBytes;
    const usize data_off = fmt == SectorFormat::Mode22352 ? 24u : 8u;
    std::vector<byte> out(static_cast<usize>(sectors) * stride, byte{0});
    for (usize s = 0u; s < sectors; ++s) {
        byte* dst = out.data() + s * stride;
        if (fmt == SectorFormat::Mode22352) std::memcpy(dst, kRawSync.data(), kRawSync.size());
        const byte submode = mode2_sectors[s] ? byte{0x24} : byte{0x08};
        const std::array<byte, 8> sub = {byte{0x01}, byte{0x02}, submode, byte{0x01},
                                         byte{0x01}, byte{0x02}, submode, byte{0x01}};
        std::memcpy(dst + data_off - 8u, sub.data(), sub.size());
        std::memcpy(dst + data_off, logical.data() + s * kIsoSectorBytes, kIsoSectorBytes);
    }
    return out;
}

#if defined(ENGINE_PLATFORM_HAS_ZIP)
struct ZipSpec {
    std::string name, data;
    bool stored = false;
};
std::vector<byte> RawDeflate(std::string_view input) {
    z_stream zs{};
    deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    std::vector<byte> out(deflateBound(&zs, static_cast<uLong>(input.size())) + 16u);
    zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(input.data()));
    zs.avail_in = static_cast<uInt>(input.size());
    zs.next_out = reinterpret_cast<Bytef*>(out.data());
    zs.avail_out = static_cast<uInt>(out.size());
    deflate(&zs, Z_FINISH);
    out.resize(zs.total_out);
    deflateEnd(&zs);
    return out;
}
void AppendZipLocalAndCd(std::vector<byte>& out, std::vector<byte>& cd, std::string_view name, ByteSpan body,
                         u32 uncomp_sz, u32 crc, u16 ver, u16 method, u32 local_off) {
    using fixtures::AppendLe16;
    using fixtures::AppendLe32;
    const auto comp_sz = static_cast<u32>(body.size());
    const auto nlen = static_cast<u16>(name.size());
    AppendLe32(out, 0x04034B50u);
    AppendLe16(out, ver);
    AppendLe16(out, 0x0800u);
    AppendLe16(out, method);
    AppendLe16(out, 0u);
    AppendLe16(out, 0x0021u);
    AppendLe32(out, crc);
    AppendLe32(out, comp_sz);
    AppendLe32(out, uncomp_sz);
    AppendLe16(out, nlen);
    AppendLe16(out, 0u);
    for (char c : name) out.push_back(static_cast<byte>(c));
    out.insert(out.end(), body.begin(), body.end());

    AppendLe32(cd, 0x02014B50u);
    AppendLe16(cd, ver);
    AppendLe16(cd, ver);
    AppendLe16(cd, 0x0800u);
    AppendLe16(cd, method);
    AppendLe16(cd, 0u);
    AppendLe16(cd, 0x0021u);
    AppendLe32(cd, crc);
    AppendLe32(cd, comp_sz);
    AppendLe32(cd, uncomp_sz);
    AppendLe16(cd, nlen);
    for (int i = 0; i < 4; ++i) AppendLe16(cd, 0u);
    AppendLe32(cd, 0u);
    AppendLe32(cd, local_off);
    for (char c : name) cd.push_back(static_cast<byte>(c));
}
void AppendEocd(std::vector<byte>& out, const std::vector<byte>& cd, u16 count, u32 cd_off,
                Opt<u32> fake_cd_sz = std::nullopt) {
    using fixtures::AppendLe16;
    using fixtures::AppendLe32;
    out.insert(out.end(), cd.begin(), cd.end());
    AppendLe32(out, 0x06054B50u);
    AppendLe16(out, 0u);
    AppendLe16(out, 0u);
    AppendLe16(out, count);
    AppendLe16(out, count);
    AppendLe32(out, fake_cd_sz.value_or(static_cast<u32>(cd.size())));
    AppendLe32(out, cd_off);
    AppendLe16(out, 0u);
}
void MakeZip(const fs::path& path, const std::vector<ZipSpec>& files) {
    std::vector<byte> out;
    std::vector<byte> cd;
    for (const auto& f : files) {
        const auto off = static_cast<u32>(out.size());
        const auto crc = static_cast<u32>(
            ::crc32(0u, reinterpret_cast<const Bytef*>(f.data.data()), static_cast<uInt>(f.data.size())));
        const bool store = f.stored || f.data.empty();
        std::vector<byte> deflated = store ? std::vector<byte>{} : RawDeflate(f.data);
        AppendZipLocalAndCd(out, cd, f.name, store ? AsBytes(f.data) : ByteSpan{deflated},
                            static_cast<u32>(f.data.size()), crc, 20u, store ? 0u : 8u, off);
    }
    const auto cd_off = static_cast<u32>(out.size());
    AppendEocd(out, cd, static_cast<u16>(files.size()), cd_off);
    WriteBinaryFile(path, out);
}

class SyntheticStoreZipSource final : public io::ByteSource {
public:
    SyntheticStoreZipSource(const std::string& name, u64 payload_size, u8 fill, Opt<u64> corrupt_off = std::nullopt,
                            Opt<u32> fake_eocd_cd_sz = std::nullopt)
        : m_fill(fill), m_corrupt_off(corrupt_off) {
        u32 crc = 0u;
        std::array<u8, 65536> blk{};
        blk.fill(fill);
        for (u64 rem = payload_size; rem > 0u;) {
            const auto chunk = static_cast<uInt>(std::min<u64>(rem, blk.size()));
            crc = static_cast<u32>(::crc32(crc, blk.data(), chunk));
            rem -= chunk;
        }
        std::vector<byte> cd;
        AppendZipLocalAndCd(m_local_hdr, cd, name, {}, static_cast<u32>(payload_size), crc, 20u, 0u, 0u);
        PutLe32(m_local_hdr, 18u, static_cast<u32>(payload_size));
        PutLe32(cd, 20u, static_cast<u32>(payload_size));
        m_payload_off = m_local_hdr.size();
        m_cd_off = m_payload_off + payload_size;
        AppendEocd(m_tail, cd, 1u, static_cast<u32>(m_cd_off), fake_eocd_cd_sz);
        m_total = m_cd_off + m_tail.size();
    }
    u64 size() const noexcept override { return m_total; }
    std::expected<usize, io::ReadError> ReadAt(u64 off, std::span<std::byte> out) const override {
        if (off > m_total) return std::unexpected(io::ReadError::OutOfRange);
        const usize n = static_cast<usize>(std::min<u64>(out.size(), m_total - off));
        max_single_read = std::max(max_single_read, n);
        total_bytes_read += n;
        std::memset(out.data(), m_fill, n);
        auto copy = [&](u64 ro, const std::vector<byte>& src) {
            const u64 lo = std::max(off, ro);
            const u64 hi = std::min(off + n, ro + src.size());
            if (lo < hi)
                std::memcpy(out.data() + static_cast<usize>(lo - off), src.data() + static_cast<usize>(lo - ro),
                            static_cast<usize>(hi - lo));
        };
        copy(0u, m_local_hdr);
        copy(m_cd_off, m_tail);
        if (m_corrupt_off) {
            const u64 pos = m_payload_off + *m_corrupt_off;
            if (pos >= off && pos < off + n) out[static_cast<usize>(pos - off)] ^= byte{0xFFu};
        }
        return n;
    }
    mutable usize max_single_read = 0u;
    mutable u64 total_bytes_read = 0u;

private:
    std::vector<byte> m_local_hdr, m_tail;
    u64 m_payload_off = 0u, m_cd_off = 0u, m_total = 0u;
    u8 m_fill = 0u;
    Opt<u64> m_corrupt_off;
};
#endif

} // namespace

TEST_CASE("foundation_host_directory_mount: overlay, symlink refusal, limits, OpenFileSource, and unicode") {
    const fixtures::TemporaryDirectory tmp;
    const auto root = tmp.Path();

    // 1. Overlay + limits + rejected trees.
    WriteTextFile(root / "base/BIN/FIELD.DAT", "base-field");
    WriteTextFile(root / "mod/bin/field.dat", "mod");
    auto base = platform::MakeDirectoryMount(root / "base");
    auto mod = platform::MakeDirectoryMount(root / "mod");
    REQUIRE((base && mod));
    Vfs vfs;
    vfs.Add(*base);
    const auto mod_id = vfs.Add(*mod);
    CHECK((ReadAll(vfs, "BIN/Field.dat;1") == "mod" && vfs.Remove(mod_id) &&
           ReadAll(vfs, "bin/field.dat") == "base-field"));

#if !defined(_WIN32)
    WriteTextFile(root / "case/A.BIN", "1");
    WriteTextFile(root / "case/a.bin", "2");
    CHECK(platform::MakeDirectoryMount(root / "case") == std::unexpected(VfsError::Ambiguous));
    WriteTextFile(root / "colon/a:b", "1");
    CHECK(platform::MakeDirectoryMount(root / "colon") == std::unexpected(VfsError::InvalidPath));
#endif
    WriteTextFile(root / "many/a", "1");
    WriteTextFile(root / "many/b", "2");
    WriteTextFile(root / "deep/1/2/3/f", "1");
    CHECK((platform::MakeDirectoryMount(root / "many", {.max_files = 1}) == std::unexpected(VfsError::TooLarge) &&
           platform::MakeDirectoryMount(root / "deep", {.max_depth = 2}) == std::unexpected(VfsError::TooLarge) &&
           platform::MakeDirectoryMount(root / "missing") == std::unexpected(VfsError::NotFound)));

    // 2. Symlinks & special files refused before and after indexing.
    WriteTextFile(root / "secret", "outside");
    WriteTextFile(root / "tree/inside", "inside");
    WriteTextFile(root / "tree/real/x", "x");
    std::error_code ec;
    fs::create_symlink(root / "secret", root / "tree/link", ec);
    if (!ec) fs::create_directory_symlink(root, root / "tree/up", ec);
#if !defined(_WIN32)
    REQUIRE_FALSE(ec);
    ::mkfifo((root / "tree/pipe").c_str(), 0600);
#endif
    if (!ec) {
        auto tree = platform::MakeDirectoryMount(root / "tree");
        REQUIRE(tree);
        Vfs lvfs;
        lvfs.Add(*tree);
        CHECK((Lists(lvfs.List(""), {{"inside", false}, {"real", true}}) &&
               lvfs.Stat("link") == std::unexpected(VfsError::NotFound) &&
               lvfs.Stat("up/secret") == std::unexpected(VfsError::NotFound)));
        fs::remove(root / "tree/inside");
        fs::create_symlink(root / "secret", root / "tree/inside", ec);
        if (!ec) {
            CHECK(lvfs.Open("inside") == std::unexpected(VfsError::Denied));
            std::array<byte, 8> out{};
            CHECK(lvfs.ReadRange("inside", 0u, out) == std::unexpected(VfsError::Denied));
        }
    }

    // 3. OpenFileSource pinning, truncation, special-file denial, and unicode.
    const fs::path upath = root / fs::path(u8"caf\u00e9") / fs::path(u8"\u65e5\u672c\u8a9e.TXT");
    fs::create_directories(upath.parent_path());
    platform::ReplaceFile(upath, "unicode");
    auto pinned = platform::OpenFileSource(upath);
    REQUIRE(pinned);
    platform::ReplaceFile(upath, "replacement");
    CHECK(ReadRange(**pinned, 0u, 7u) == "unicode");
    auto fresh = platform::OpenFileSource(upath);
    REQUIRE(fresh);
    fs::resize_file(upath, 4u);
    CHECK(ReadRange(**fresh, 0u, 11u) == "<error>");
#if !defined(_WIN32)
    CHECK(platform::OpenFileSource(root / "tree/pipe") == std::unexpected(VfsError::Denied));
    fs::create_symlink(upath, root / "link.bin", ec);
    CHECK(platform::OpenFileSource(root / "link.bin") == std::unexpected(VfsError::Denied));
#endif
}

TEST_CASE("foundation_host_writable_directory_and_path_confinement") {
    const fixtures::TemporaryDirectory tmp;
    const auto root = tmp.Path();

    // 1. Replace, remove, tmp filtering, size limit, RLIMIT_FSIZE preservation.
    auto saves = platform::WritableDirectory::OpenRoot(root / "store", {.max_file_size = 16});
    REQUIRE(saves);
    platform::WritableDirectory& store = **saves;
    CHECK(store.Replace("Saves/Slot1.SAV;1", AsBytes("old")).has_value());
    CHECK((store.Stat("saves/slot1.sav").has_value() && DiskText(root / "store/saves/slot1.sav") == "old"));
    CHECK(store.Replace("saves/slot1.sav", AsBytes("seventeen bytes!!")) == std::unexpected(VfsError::TooLarge));
    CHECK(DiskText(root / "store/saves/slot1.sav") == "old");
#if !defined(_WIN32)
    std::signal(SIGXFSZ, SIG_IGN);
    rlimit orig{};
    ::getrlimit(RLIMIT_FSIZE, &orig);
    rlimit tight = orig;
    tight.rlim_cur = 4;
    ::setrlimit(RLIMIT_FSIZE, &tight);
    const auto partial = store.Replace("saves/slot1.sav", AsBytes("twelve bytes"));
    ::setrlimit(RLIMIT_FSIZE, &orig);
    CHECK((partial == std::unexpected(VfsError::Io) && DiskText(root / "store/saves/slot1.sav") == "old"));
#endif
    CHECK(store.Replace("../escape", AsBytes("x")) == std::unexpected(VfsError::InvalidPath));
    CHECK(store.Remove("saves/slot1.sav").has_value());

    // 2. Symlink escape refusal in WritableDirectory.
    WriteTextFile(root / "outside/secret", "secret");
    std::error_code ec;
    fs::create_symlink(root / "outside/secret", root / "store/link", ec);
    if (!ec) fs::create_directory_symlink(root / "outside", root / "store/dirlink", ec);
    if (!ec) {
        CHECK((store.Stat("link") == std::unexpected(VfsError::Denied) &&
               store.Open("dirlink/secret") == std::unexpected(VfsError::Denied) &&
               store.Replace("dirlink/new", AsBytes("planted")) == std::unexpected(VfsError::Denied) &&
               !fs::exists(root / "outside/new")));
        fs::create_directory_symlink(root / "outside", root / "linked-store", ec);
        CHECK(platform::WritableDirectory::OpenRoot(root / "linked-store") == std::unexpected(VfsError::Denied));
    }

    // 3. Backend path confinement guards.
    REQUIRE(store.Replace("sub/inside.sav", AsBytes("ok")).has_value());
    for (const std::string_view bad : {"../outside/secret", "/etc/passwd", ".", ""}) {
        CHECK((store.Stat(bad) == std::unexpected(VfsError::InvalidPath) &&
               store.Open(bad) == std::unexpected(VfsError::InvalidPath)));
    }
    auto rh = platform::backend::OpenRoot(root / "store", platform::backend::RootAccess::Read);
    REQUIRE(rh);
    for (const std::string_view bad : {"..", ".", "sub//nested", "sub/", "/etc"})
        CHECK(platform::backend::OpenDirectory(*rh, bad) == std::unexpected(VfsError::Denied));
    for (const std::string_view bad : {"../outside/secret", "/etc/passwd", "."})
        CHECK(platform::backend::OpenFile(*rh, bad) == std::unexpected(VfsError::Denied));
    for (const std::string_view bad :
         {"/sub/inside.sav", "sub//inside.sav", "sub/./inside.sav", "sub/../sub/inside.sav"})
        CHECK(platform::backend::OpenRelative(*rh, bad) == std::unexpected(VfsError::Denied));
}

void CheckStreamRanges(const Vfs& vfs, usize sector_size) {
    constexpr StrView kStreamPath = "MEDIA//.\\CLIP.STR;1";
    const auto expected = ReadAll(vfs, kStreamPath);
    REQUIRE(expected.size() == 2u * sector_size);
    std::array<byte, kMode2SectorBytes> out{};
    const auto sector = MutByteSpan{out}.first(sector_size);
    for (const usize offset : {usize{0}, sector_size}) {
        const fixtures::AllocationCounter counter;
        // Include the mount snapshot in the measured read.
        const auto read = Vfs{vfs}.ReadRange(kStreamPath, offset, sector);
        const auto allocations = counter.Finish();
        REQUIRE(read == sector_size);
        CHECK(allocations == 0u);
        CHECK(std::ranges::equal(sector, AsBytes(expected).subspan(offset, sector_size)));
    }
    const auto cross = vfs.ReadRange(kStreamPath, sector_size - 1u, out);
    REQUIRE(cross == std::min(out.size(), sector_size + 1u));
    CHECK(std::ranges::equal(ByteSpan{out}.first(*cross), AsBytes(expected).subspan(sector_size - 1u, *cross)));
}

TEST_CASE("platform::MakeIsoMount and MakeSourceMount: 2048/2336/2352, CUE, lazy reads, hybrid, and security") {
    const fixtures::TemporaryDirectory tmp;
    const auto root = tmp.Path();

    std::string stream_payload(2u * kIsoSectorBytes, '\x5A');
    std::memcpy(stream_payload.data(), "STREAM-SEC0", 11u);
    std::memcpy(stream_payload.data() + kIsoSectorBytes, "STREAM-SEC1", 11u);
    const std::vector<SyntheticEntry> entries = {{"DATA/CONFIG.TXT", "alpha-beta", false},
                                                 {"MEDIA/CLIP.STR", stream_payload, true}};

    for (const auto& [fmt, fname] : std::array<std::pair<SectorFormat, const char*>, 3>{{
             {SectorFormat::Iso2048, "disc_2048.iso"},
             {SectorFormat::Mode22336, "disc_2336.bin"},
             {SectorFormat::Mode22352, "disc_2352.bin"},
         }}) {
        WriteBinaryFile(root / fname, BuildSyntheticImage(entries, fmt));
        auto mount = platform::MakeIsoMount(root / fname);
        REQUIRE(mount);
        CHECK(ReadAll(**mount, "data/config.txt") == "alpha-beta");
        auto st = (*mount)->Stat("media/clip.str");
        REQUIRE(st);
        const auto sector_size = fmt == SectorFormat::Iso2048 ? kIsoSectorBytes : kMode2SectorBytes;
        CHECK(st->size == 2u * sector_size);
        Vfs vfs;
        vfs.Add(*mount);
        CheckStreamRanges(vfs, sector_size);
    }

    // Lazy mount: Mode 2/2352 never eagerly reads untouched file sectors.
    struct CountingSource final : io::ByteSource {
        std::vector<byte> data;
        mutable std::vector<std::pair<u64, u64>> spans;
        explicit CountingSource(std::vector<byte> b) : data(std::move(b)) {}
        u64 size() const noexcept override { return data.size(); }
        Expected<usize, io::ReadError> ReadAt(u64 off, MutByteSpan out) const override {
            const usize take = std::min<usize>(out.size(), data.size() - static_cast<usize>(off));
            if (take > 0u) {
                spans.emplace_back(off, off + take);
                std::memcpy(out.data(), data.data() + off, take);
            }
            return take;
        }
    };
    auto backing = std::make_shared<CountingSource>(BuildSyntheticImage(entries, SectorFormat::Mode22352));
    std::vector<platform::IsoFileRecord> recs;
    auto lazy_m = platform::MakeIsoMount(backing, &recs);
    REQUIRE((lazy_m && !recs.empty()));
    for (const auto& rec : recs) {
        const u64 fb = u64{rec.lba} * kRawSectorBytes;
        const u64 fe = (u64{rec.lba} + std::max<u64>(1u, (u64{rec.size} + kIsoSectorBytes - 1u) / kIsoSectorBytes)) *
                       kRawSectorBytes;
        for (const auto& [rb, re] : backing->spans) CHECK_FALSE((rb < fe && re > fb));
    }

    // Hybrid folder (ISO + loose override) & ZIP source.
    fixtures::WriteStoredZipText(root / "archive.zip", {{"ASSETS/HELLO.TXT", "from-zip"}});
    CHECK(ReadAll(**platform::MakeSourceMount(root / "archive.zip"), "assets/hello.txt") == "from-zip");
    const auto hybrid = root / "hybrid";
    WriteBinaryFile(
        hybrid / "base.iso",
        BuildSyntheticImage({{"DATA/BASE.TXT", "base", false}, {"DATA/OV.TXT", "old", false}}, SectorFormat::Iso2048));
    WriteTextFile(hybrid / "DATA/OV.TXT", "new");
    Vfs hvfs;
    REQUIRE(platform::MountSourceIntoVfs(hvfs, hybrid, 10));
    CHECK((ReadAll(hvfs, "data/base.txt") == "base" && ReadAll(hvfs, "data/ov.txt") == "new" &&
           hvfs.Stat("base.iso") == std::unexpected(VfsError::NotFound)));
    const auto raw = BuildSyntheticImage({{"CLIP.STR", stream_payload, true}}, SectorFormat::Mode22352);
    WriteBinaryFile(root / "loose/MEDIA/CLIP.STR", ByteSpan{raw}.last(2u * kRawSectorBytes));
    const auto loose = platform::MakeSourceMount(root / "loose");
    REQUIRE(loose);
    Vfs folder;
    folder.Add(*loose);
    std::array<byte, 2u * kMode2SectorBytes> normalized{};
    REQUIRE(folder.ReadRange("media/clip.str", 0u, normalized) == normalized.size());
    CHECK(ToText(normalized) == ReadAll(**lazy_m, "media/clip.str"));

    // CUE traversal & symlink escape security.
    const auto cdir = root / "cue_dir";
    const auto img = BuildSyntheticImage({{"DATA/OK.TXT", "safe", false}}, SectorFormat::Iso2048);
    WriteBinaryFile(root / "outside/target.bin", img);
    WriteBinaryFile(cdir / "sub/track.bin", img);
    for (const auto& [name, target] : std::array<std::pair<const char*, const char*>, 4>{{
             {"traversal.cue", "../outside/target.bin"},
             {"absolute.cue", "/etc/passwd"},
             {"dot.cue", "./disc.bin"},
             {"empty_seg.cue", "sub//track.bin"},
         }}) {
        WriteTextFile(cdir / name, std::string("FILE \"") + target + "\" BINARY\n");
        CHECK((platform::MakeIsoMount(cdir / name) == std::unexpected(VfsError::InvalidPath) &&
               platform::ResolveCueTrackPath(cdir / name) == std::unexpected(VfsError::InvalidPath)));
    }
    std::error_code ec;
    fs::create_symlink(root / "outside/target.bin", cdir / "sym.bin", ec);
    if (!ec) {
        WriteTextFile(cdir / "sym.cue", "FILE \"sym.bin\" BINARY\n");
        CHECK(platform::MakeIsoMount(cdir / "sym.cue") == std::unexpected(VfsError::Denied));
    }
    WriteTextFile(cdir / "valid.cue", "FILE \"SUB\\TRACK.BIN\" BINARY\n");
    CHECK(ReadAll(**platform::MakeIsoMount(cdir / "valid.cue"), "data/ok.txt") == "safe");
}

#if defined(ENGINE_PLATFORM_HAS_ZIP)
TEST_CASE("foundation_host_zip_mount: security, zip-slip, bombs, symlinks, zstd, ZIP64, and streaming") {
    const fixtures::TemporaryDirectory tmp;
    const auto root = tmp.Path();

    // 1. Overlay + rejected archives (zip-slip, ambiguous, bomb, encrypted, CRC).
    MakeZip(root / "base.zip", {{"BIN/FIELD.DAT", "base-field"}});
    MakeZip(root / "mod.zip", {{"bin/field.dat", "mod-field"}});
    Vfs vfs;
    vfs.Add(*platform::MakeZipMount(root / "base.zip"));
    vfs.Add(*platform::MakeZipMount(root / "mod.zip"));
    CHECK(ReadAll(vfs, "Bin/Field.DAT;1") == "mod-field");

    WriteTextFile(root / "noise.zip", "not a zip");
    CHECK(platform::MakeZipMount(root / "noise.zip") == std::unexpected(VfsError::Corrupt));
    MakeZip(root / "escape.zip", {{"../evil", "x"}});
    CHECK(platform::MakeZipMount(root / "escape.zip") == std::unexpected(VfsError::InvalidPath));
    MakeZip(root / "twice.zip", {{"a.txt", "1"}, {"A.TXT", "2"}});
    CHECK(platform::MakeZipMount(root / "twice.zip") == std::unexpected(VfsError::Ambiguous));
    MakeZip(root / "bomb.zip", {{"zeros", std::string(1 << 20, '\0')}});
    CHECK(platform::MakeZipMount(root / "bomb.zip", {.max_ratio = 100}) == std::unexpected(VfsError::TooLarge));

    MakeZip(root / "locked.zip", {{"secret", std::string(64, 'h')}});
    auto locked = DiskText(root / "locked.zip");
    for (const auto& [sig, flg] : {std::pair{std::string_view("PK\3\4", 4), 6u}, {std::string_view("PK\1\2", 4), 8u}})
        for (auto at = locked.find(sig); at != std::string::npos; at = locked.find(sig, at + 1u)) locked[at + flg] |= 1;
    WriteTextFile(root / "locked.zip", locked);
    CHECK(platform::MakeZipMount(root / "locked.zip") == std::unexpected(VfsError::Denied));

    MakeZip(root / "crc.zip", {{"data", "PAYLOAD-PAYLOAD", true}});
    auto crc_b = DiskText(root / "crc.zip");
    crc_b[crc_b.find("PAYLOAD-PAYLOAD")] = 'X';
    WriteTextFile(root / "crc.zip", crc_b);
    CHECK((*platform::MakeZipMount(root / "crc.zip"))->Open("data") == std::unexpected(VfsError::Corrupt));

    // 2. Unix symlink entries skipped.
    MakeZip(root / "links.zip", {{"link", "msg"}, {"msg", "text"}});
    auto lb = DiskText(root / "links.zip");
    const auto p1 = lb.find("PK\1\2");
    const auto p2 = lb.find("PK\1\2", p1 + 1u);
    REQUIRE((p1 != std::string::npos && p2 != std::string::npos));
    lb[p1 + 5u] = 3;
    lb[p2 + 5u] = 3;
    core::StoreLe(lb.data() + p1 + 40u, u16{0120777});
    core::StoreLe(lb.data() + p2 + 40u, u16{0600});
    WriteTextFile(root / "links.zip", lb);
    auto lm = platform::MakeZipMount(root / "links.zip");
    REQUIRE(lm);
    CHECK(((*lm)->Stat("link") == std::unexpected(VfsError::NotFound) && ReadAll(**lm, "msg") == "text"));

  #if !defined(__EMSCRIPTEN__)
    // 3. Zstd method 93 roundtrip & corrupt rejection.
    std::string payload;
    for (int i = 0; i < 32; ++i) payload += "zstd_zip_method_93_roundtrip_payload_";
    const auto comp = io::ZstdCompress(AsBytes(payload), 3);
    REQUIRE(comp);
    const auto crc = static_cast<u32>(
        ::crc32(0u, reinterpret_cast<const Bytef*>(payload.data()), static_cast<uInt>(payload.size())));
    auto write_zstd = [&](const fs::path& p, ByteSpan body) {
        std::vector<byte> zout;
        std::vector<byte> zcd;
        AppendZipLocalAndCd(zout, zcd, "data/story.bin", body, static_cast<u32>(payload.size()), crc, 63u, 93u, 0u);
        AppendEocd(zout, zcd, 1u, static_cast<u32>(zout.size()));
        WriteBinaryFile(p, zout);
    };
    write_zstd(root / "zstd_good.zip", *comp);
    CHECK(io::ReadText(**platform::MakeZipMount(root / "zstd_good.zip"), "data/story.bin", payload.size() + 64u) ==
          payload);
    auto bad_z = *comp;
    bad_z[bad_z.size() / 2u] ^= byte{0xFFu};
    write_zstd(root / "zstd_bad.zip", bad_z);
    CHECK(io::ReadText(**platform::MakeZipMount(root / "zstd_bad.zip"), "data/story.bin", payload.size() + 64u) ==
          std::unexpected(VfsError::Corrupt));
  #endif

    // 4. Directory budget before alloc, 70 MiB MovieCapable streaming, mid-payload corruption, and ModArchive caps.
    auto huge_cd = std::make_shared<SyntheticStoreZipSource>("movie.webm", 128u * 1024u, 0x5Au, std::nullopt,
                                                             u32{128u * 1024u * 1024u});
    CHECK((io::MakeZipMount(huge_cd, {.max_directory_bytes = 65536u}) == std::unexpected(VfsError::TooLarge) &&
           huge_cd->total_bytes_read <= 65557u));

    constexpr u64 kMovie = u64{70} * core::kBytesPerMiB;
    auto movie_src = std::make_shared<SyntheticStoreZipSource>("assets/movies/intro.webm", kMovie, 0xA5u);
    auto mm = io::MakeZipMount(movie_src, io::ZipLimits::MovieCapable());
    REQUIRE(mm);
    movie_src->max_single_read = 0u;
    auto op = (*mm)->Open("assets/movies/intro.webm");
    REQUIRE((op && (*op)->size() == kMovie && movie_src->max_single_read <= 65536u));
    std::array<byte, 16> s{};
    CHECK(((*op)->ReadAt(kMovie - 16u, s) == 16u && s[0] == byte{0xA5u}));

    auto corrupt_mid = std::make_shared<SyntheticStoreZipSource>("assets/movies/corrupt.webm", u64{512} * 1024u, 0x3Cu,
                                                                 u64{256} * 1024u);
    CHECK((*io::MakeZipMount(corrupt_mid))->Open("assets/movies/corrupt.webm") == std::unexpected(VfsError::Corrupt));

    constexpr auto kModLimits = io::ZipLimits::ModArchive();
    CHECK((kModLimits.max_entries == std::numeric_limits<usize>::max() && kModLimits.max_ratio == 0u));
}
#endif
