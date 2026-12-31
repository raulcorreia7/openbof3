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
#include <fixtures/test_helpers.hpp>
#include <latch>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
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

usize EntriesOnDisk(const fs::path& dir) {
    return static_cast<usize>(std::distance(fs::directory_iterator(dir), fs::directory_iterator()));
}

constexpr std::array<byte, 12> kRawSync = {byte{0x00}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
                                           byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x00}};

// --- Synthetic ISO image builder ---
struct SyntheticEntry {
    std::string path;
    std::string bytes;
    bool mode2_xa = false;
};
struct IsoNode {
    std::string name{};
    bool directory = false;
    bool mode2_xa = false;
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
    if (const usize slash = path.find('/'); slash != std::string_view::npos) {
        InsertNode(EnsureDir(root, path.substr(0u, slash)), path.substr(slash + 1u), std::move(bytes), mode2_xa);
    } else {
        root.children.push_back(IsoNode{.name = std::string(path), .mode2_xa = mode2_xa, .bytes = std::move(bytes)});
    }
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
            if (c.mode2_xa) {
                const u32 n = static_cast<u32>((c.bytes.size() + kIsoSectorBytes - 1u) / kIsoSectorBytes);
                for (u32 s = 0u; s < n; ++s) mode2_sectors[c.lba + s] = true;
            }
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
    std::string name;
    std::string data;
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
    const u32 cd_sz = fake_cd_sz.value_or(static_cast<u32>(cd.size()));
    out.insert(out.end(), cd.begin(), cd.end());
    AppendLe32(out, 0x06054B50u);
    AppendLe16(out, 0u);
    AppendLe16(out, 0u);
    AppendLe16(out, count);
    AppendLe16(out, count);
    AppendLe32(out, cd_sz);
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
        const ByteSpan body = store ? AsBytes(f.data) : ByteSpan{deflated};
        AppendZipLocalAndCd(out, cd, f.name, body, static_cast<u32>(f.data.size()), crc, 20u, store ? 0u : 8u, off);
    }
    const auto cd_off = static_cast<u32>(out.size());
    AppendEocd(out, cd, static_cast<u16>(files.size()), cd_off);
    WriteBinaryFile(path, out);
}

u64 PackedSize(const fs::path& path) {
    const auto bytes = ReadHostFile(path);
    return core::ReadLe<u32>(std::span{bytes}, 18u).value_or(0u);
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
        // Patch local/CD comp_size (offset 18 in local, 20 in CD) to payload_size since body was omitted.
        PutLe32(m_local_hdr, 18u, static_cast<u32>(payload_size));
        PutLe32(cd, 20u, static_cast<u32>(payload_size));
        m_payload_off = m_local_hdr.size();
        m_cd_off = m_payload_off + payload_size;
        AppendEocd(m_tail, cd, 1u, static_cast<u32>(m_cd_off), fake_eocd_cd_sz);
        m_total = m_cd_off + m_tail.size();
    }

    [[nodiscard]] u64 size() const noexcept override { return m_total; }

    [[nodiscard]] std::expected<usize, io::ReadError> ReadAt(u64 off, std::span<std::byte> out) const override {
        if (off > m_total) return std::unexpected(io::ReadError::OutOfRange);
        const usize n = static_cast<usize>(std::min<u64>(out.size(), m_total - off));
        max_single_read = std::max(max_single_read, n);
        total_bytes_read += n;
        std::memset(out.data(), m_fill, n);
        CopyReg(off, out.first(n), 0u, m_local_hdr);
        CopyReg(off, out.first(n), m_cd_off, m_tail);
        if (m_corrupt_off) {
            const u64 pos = m_payload_off + *m_corrupt_off;
            if (pos >= off && pos < off + n) out[static_cast<usize>(pos - off)] ^= byte{0xFFu};
        }
        return n;
    }

    mutable usize max_single_read = 0u;
    mutable u64 total_bytes_read = 0u;

private:
    static void CopyReg(u64 roff, std::span<byte> dst, u64 reg_off, const std::vector<byte>& src) {
        const u64 lo = std::max(roff, reg_off);
        const u64 hi = std::min(roff + dst.size(), reg_off + src.size());
        if (lo < hi) {
            std::memcpy(dst.data() + static_cast<usize>(lo - roff), src.data() + static_cast<usize>(lo - reg_off),
                        static_cast<usize>(hi - lo));
        }
    }
    std::vector<byte> m_local_hdr, m_tail;
    u64 m_payload_off = 0u, m_cd_off = 0u, m_total = 0u;
    u8 m_fill = 0u;
    Opt<u64> m_corrupt_off;
};
#endif

} // namespace

TEST_CASE("foundation_host_directory_mount") {
    const fixtures::TemporaryDirectory tmp;
    const auto root = tmp.Path();

    // 1. Reads, overlay, List, Remove, ReadRange.
    {
        const auto d = root / "overlay";
        WriteTextFile(d / "base/BIN/FIELD.DAT", "base-field");
        WriteTextFile(d / "base/BIN/WORLD.DAT", "base-world");
        WriteTextFile(d / "base/readme.txt", "hello");
        WriteTextFile(d / "mod/bin/field.dat", "mod");
        auto base = platform::MakeDirectoryMount(d / "base");
        auto mod = platform::MakeDirectoryMount(d / "mod");
        REQUIRE((base && mod));
        Vfs vfs;
        vfs.Add(*base);
        const auto mod_id = vfs.Add(*mod);
        CHECK(ReadAll(vfs, "BIN/Field.dat;1") == "mod");
        CHECK(ReadAll(vfs, "bin/world.dat") == "base-world");
        CHECK(vfs.Stat("readme.txt")->size == 5u);
        CHECK(Lists(vfs.List("bin"), {{"field.dat", false}, {"world.dat", false}}));
        CHECK(Lists(vfs.List(""), {{"bin", true}, {"readme.txt", false}}));
        CHECK(vfs.Stat("bin/none") == std::unexpected(VfsError::NotFound));
        vfs.Remove(mod_id);
        CHECK(ReadAll(vfs, "bin/field.dat") == "base-field");
        std::array<byte, 4> out{};
        CHECK((vfs.ReadRange("bin/world.dat", 5u, out) == 4u && out[0] == byte{'w'}));
        CHECK(vfs.ReadRange("bin/world.dat", 11u, out) == std::unexpected(VfsError::OutOfRange));
    }

    // 2. Symlinks & special files refused before and after indexing.
    {
        const auto d = root / "links";
        WriteTextFile(d / "secret", "outside");
        WriteTextFile(d / "tree/inside", "inside");
        WriteTextFile(d / "tree/real/x", "x");
        std::error_code ec;
        fs::create_symlink(d / "secret", d / "tree/link", ec);
        bool links_ok = !ec;
        if (links_ok) {
            fs::create_directory_symlink(d, d / "tree/up", ec);
            links_ok = !ec;
        }
#if !defined(_WIN32)
        REQUIRE(links_ok);
        ::mkfifo((d / "tree/pipe").c_str(), 0600);
#endif
        if (links_ok) {
            auto tree = platform::MakeDirectoryMount(d / "tree");
            REQUIRE(tree);
            Vfs vfs;
            vfs.Add(*tree);
            CHECK(Lists(vfs.List(""), {{"inside", false}, {"real", true}}));
            CHECK(vfs.Stat("link") == std::unexpected(VfsError::NotFound));
            CHECK(vfs.Stat("up/secret") == std::unexpected(VfsError::NotFound));
#if !defined(_WIN32)
            CHECK(vfs.Stat("pipe") == std::unexpected(VfsError::NotFound));
#endif
            fs::rename(d / "tree/real", d / "tree/moved");
            WriteTextFile(d / "elsewhere/x", "escaped");
            fs::create_directory_symlink(d / "elsewhere", d / "tree/real", ec);
            if (!ec) CHECK(vfs.Open("real/x") == std::unexpected(VfsError::Denied));
            fs::remove(d / "tree/inside");
            fs::create_symlink(d / "secret", d / "tree/inside", ec);
            if (!ec) CHECK(vfs.Open("inside") == std::unexpected(VfsError::Denied));
        }
    }

    // 3. Rejected trees.
    {
        const auto d = root / "rejected";
#if !defined(_WIN32)
        WriteTextFile(d / "case/A.BIN", "1");
        WriteTextFile(d / "case/a.bin", "2");
        CHECK(platform::MakeDirectoryMount(d / "case") == std::unexpected(VfsError::Ambiguous));
        WriteTextFile(d / "colon/a:b", "1");
        CHECK(platform::MakeDirectoryMount(d / "colon") == std::unexpected(VfsError::InvalidPath));
#endif
        WriteTextFile(d / "many/a", "1");
        WriteTextFile(d / "many/b", "2");
        WriteTextFile(d / "deep/1/2/3/f", "1");
        CHECK(platform::MakeDirectoryMount(d / "many", {.max_files = 1}) == std::unexpected(VfsError::TooLarge));
        CHECK(platform::MakeDirectoryMount(d / "deep", {.max_depth = 2}) == std::unexpected(VfsError::TooLarge));
        CHECK(platform::MakeDirectoryMount(d / "deep", {.max_depth = 3}).has_value());
        CHECK(platform::MakeDirectoryMount(d / "missing") == std::unexpected(VfsError::NotFound));
        CHECK(platform::MakeDirectoryMount(d / "many/a") == std::unexpected(VfsError::Denied));
    }

    // 4. OpenFileSource (ranges, relative path, rename/replace pinning, truncation, special files).
    {
        const auto d = root / "source";
        WriteTextFile(d / "bytes.bin", "0123456789");
        auto src = platform::OpenFileSource(d / "bytes.bin");
        REQUIRE(src);
        CHECK((*src)->size() == 10u);
        std::array<byte, 4> out{};
        CHECK(ReadRange(**src, 0u, 4u) == "0123");
        CHECK(ReadRange(**src, 8u, 4u) == "89");
        CHECK((**src).ReadAt(10u, out) == 0u);
        CHECK((**src).ReadAt(0u, std::span<byte>{}) == 0u);
        CHECK((**src).ReadAt(11u, out) == std::unexpected(io::ReadError::OutOfRange));
        CHECK((**src).ReadAt(std::numeric_limits<u64>::max(), out) == std::unexpected(io::ReadError::OutOfRange));

        {
            struct CwdGuard {
                fs::path prev = fs::current_path();
                explicit CwdGuard(const fs::path& p) { fs::current_path(p); }
                ~CwdGuard() { fs::current_path(prev); }
            } cwd(d);
            const auto rel = fs::relative(d / "bytes.bin", fs::current_path());
            CHECK_FALSE(rel.is_absolute());
            auto by_rel = platform::OpenFileSource(rel);
            REQUIRE(by_rel);
            CHECK(ReadRange(**by_rel, 0u, 10u) == "0123456789");
        }

        auto pinned = platform::OpenFileSource(d / "bytes.bin");
        REQUIRE(pinned);
        fs::rename(d / "bytes.bin", d / "renamed.bin");
        CHECK(ReadRange(**pinned, 0u, 10u) == "0123456789");
        CHECK(platform::OpenFileSource(d / "bytes.bin") == std::unexpected(VfsError::NotFound));

        auto replaced = platform::OpenFileSource(d / "renamed.bin");
        REQUIRE(replaced);
        platform::ReplaceFile(d / "renamed.bin", "replacement");
        CHECK(ReadRange(**replaced, 0u, 10u) == "0123456789");
        auto fresh = platform::OpenFileSource(d / "renamed.bin");
        REQUIRE(fresh);
        CHECK(ReadRange(**fresh, 0u, 11u) == "replacement");

        fs::resize_file(d / "renamed.bin", 4u);
        CHECK(ReadRange(**fresh, 0u, 11u) == "<error>");
        fs::create_directories(d / "dir");
        CHECK(platform::OpenFileSource(d / "dir") == std::unexpected(VfsError::Denied));
        CHECK(platform::OpenFileSource(d / "missing.bin") == std::unexpected(VfsError::NotFound));
#if !defined(_WIN32)
        ::mkfifo((d / "fifo").c_str(), 0600);
        CHECK(platform::OpenFileSource(d / "fifo") == std::unexpected(VfsError::Denied));
        fs::create_symlink(d / "renamed.bin", d / "link.bin");
        CHECK(platform::OpenFileSource(d / "link.bin") == std::unexpected(VfsError::Denied));
#else
        CHECK(platform::OpenFileSource(fs::path(L"NUL")) == std::unexpected(VfsError::Denied));
        std::error_code ec;
        fs::create_symlink(d / "renamed.bin", d / "link.bin", ec);
        if (!ec) CHECK(platform::OpenFileSource(d / "link.bin") == std::unexpected(VfsError::Denied));
#endif
    }

    // 5. Unicode names + rename pinning.
    {
        const auto d = root / "unicode";
        const fs::path folder = fs::path(u8"caf\u00e9");
        const fs::path path = d / folder / fs::path(u8"\u65e5\u672c\u8a9e.TXT");
        fs::create_directories(path.parent_path());
        platform::ReplaceFile(path, "unicode");
        CHECK(platform::ReadFile(path, 7u) == "unicode");
        auto mount = platform::MakeDirectoryMount(d);
        REQUIRE(mount);
        Vfs vfs;
        vfs.Add(*mount);
        CHECK(ReadAll(vfs, "caf\xc3\xa9/\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.txt") == "unicode");
        CHECK(Lists(vfs.List("caf\xc3\xa9"), {{"\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.txt", false}}));
        auto pinned = platform::OpenFileSource(path);
        REQUIRE(pinned);
        const fs::path moved = d / folder / fs::path(u8"renamed-\u65e5\u672c\u8a9e.txt");
        fs::rename(path, moved);
        CHECK(ReadRange(**pinned, 0u, 7u) == "unicode");
        CHECK(platform::OpenFileSource(path) == std::unexpected(VfsError::NotFound));
        CHECK(ReadRange(**platform::OpenFileSource(moved), 0u, 7u) == "unicode");
    }

    // 6. Parallel reads & truncated mount file.
    {
        const auto d = root / "parallel";
        std::string payload(4096u, '\0');
        for (usize i = 0u; i < payload.size(); ++i) payload[i] = static_cast<char>((i * 131u + 7u) & 0xffu);
        WriteTextFile(d / "parallel.bin", payload);
        auto mount = platform::MakeDirectoryMount(d);
        auto src = platform::OpenFileSource(d / "parallel.bin");
        REQUIRE((mount && src));
        std::latch start{1};
        std::array<bool, 4> passed{};
        {
            std::vector<std::jthread> threads;
            threads.reserve(4u);
            for (usize w = 0u; w < 4u; ++w) {
                threads.emplace_back([&, w] {
                    bool ok = true;
                    start.wait();
                    for (usize r = 0u; r < 100u && ok; ++r) {
                        const u64 off = (w * 509u + r * 97u) % (payload.size() - 64u);
                        const usize len = 1u + ((w * 31u + r * 13u) % 64u);
                        const auto exp = std::string_view(payload).substr(static_cast<usize>(off), len);
                        auto opened = (*mount)->Open("parallel.bin");
                        ok = opened.has_value() && ReadRange(**src, off, len) == exp &&
                             ReadRange(**opened, off, len) == exp;
                    }
                    passed[w] = ok;
                });
            }
            start.count_down();
        }
        for (bool ok : passed) CHECK(ok);

        WriteTextFile(root / "shrink/f", "0123456789");
        auto sm = platform::MakeDirectoryMount(root / "shrink");
        REQUIRE(sm);
        auto sf = (*sm)->Open("f");
        REQUIRE(sf);
        fs::resize_file(root / "shrink/f", 4u);
        std::array<byte, 10> out{};
        CHECK((*sf)->ReadAt(0u, out) == std::unexpected(io::ReadError::SourceFailed));
        CHECK((*sf)->ReadAt(0u, std::span{out}.first(4u)) == 4u);
    }
}

TEST_CASE("foundation_host_writable_directory") {
    const fixtures::TemporaryDirectory tmp;
    const auto root = tmp.Path();

    // 1. Overlay, replace, foreign/tmp filtering, remove, errors.
    {
        const auto d = root / "overlay";
        WriteTextFile(d / "defaults/saves/slot1.sav", "default");
        auto defs = platform::MakeDirectoryMount(d / "defaults");
        auto saves = platform::WritableDirectory::OpenRoot(d / "user/data");
        REQUIRE((defs && saves));
        auto& store = **saves;
        Vfs vfs;
        vfs.Add(*defs);
        vfs.Add(*saves);
        CHECK(ReadAll(vfs, "saves/slot1.sav") == "default");
        CHECK(store.Replace("Saves/Slot1.SAV;1", AsBytes("first")).has_value());
        CHECK(DiskText(d / "user/data/saves/slot1.sav") == "first");
        CHECK(ReadAll(vfs, "SAVES/SLOT1.SAV") == "first");
        CHECK(store.Replace("saves/slot1.sav", AsBytes("second, longer")).has_value());
        CHECK(ReadAll(vfs, "saves/slot1.sav") == "second, longer");
        CHECK(vfs.Stat("saves")->directory);

        WriteTextFile(d / "user/data/saves/Foreign.TXT", "x");
#if defined(_WIN32)
        WriteTextFile(d / "user/data/saves/slot2.sav.TMP-1-2-3", "partial");
#else
        WriteTextFile(d / "user/data/saves/slot2.sav:tmp:1:1", "partial");
#endif
        CHECK(Lists(store.List("saves"), {{"slot1.sav", false}}));
        for (int i = 0; i < 3; ++i) CHECK(Lists(store.List(""), {{"saves", true}}));
        CHECK(store.Remove("saves/slot1.sav").has_value());
        CHECK(store.Remove("saves/slot1.sav") == std::unexpected(VfsError::NotFound));
        CHECK(ReadAll(vfs, "saves/slot1.sav") == "default");
        CHECK(store.Remove("saves") == std::unexpected(VfsError::Denied));
        CHECK(store.Replace("../escape", AsBytes("x")) == std::unexpected(VfsError::InvalidPath));
    }

    // 2. Unicode names.
    {
        const auto d = root / "unicode";
        auto saves = platform::WritableDirectory::OpenRoot(d);
        REQUIRE(saves);
        auto& store = **saves;
        Vfs vfs;
        vfs.Add(*saves);
        const std::string vpath = "saves/caf\xc3\xa9/\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.SAV";
        const fs::path dpath = d / fs::path(u8"saves") / fs::path(u8"caf\u00e9") / fs::path(u8"\u65e5\u672c\u8a9e.sav");
        CHECK(store.Replace(vpath, AsBytes("first")).has_value());
        CHECK(store.Replace(vpath, AsBytes("second")).has_value());
        CHECK(DiskText(dpath) == "second");
        CHECK(ReadAll(vfs, "saves/caf\xc3\xa9/\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.sav") == "second");
        CHECK(Lists(store.List("saves/caf\xc3\xa9"), {{"\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.sav", false}}));
        CHECK(store.Remove(vpath).has_value());
        CHECK_FALSE(fs::exists(dpath));
#if defined(_WIN32)
        CHECK(store.Replace(std::string_view("\xff", 1), AsBytes("x")) == std::unexpected(VfsError::Denied));
#endif
    }

    // 3. Failures preserve old file & leave no temp files.
    {
        const auto d = root / "failures";
        auto saves = platform::WritableDirectory::OpenRoot(d, {.max_file_size = 16});
        REQUIRE(saves);
        auto& store = **saves;
        CHECK(store.Replace("slot.sav", AsBytes("old")).has_value());
        CHECK(store.Replace("slot.sav", AsBytes("seventeen bytes!!")) == std::unexpected(VfsError::TooLarge));
        CHECK(DiskText(d / "slot.sav") == "old");
#if !defined(_WIN32)
        std::signal(SIGXFSZ, SIG_IGN);
        rlimit orig{};
        ::getrlimit(RLIMIT_FSIZE, &orig);
        rlimit tight = orig;
        tight.rlim_cur = 4;
        ::setrlimit(RLIMIT_FSIZE, &tight);
        const auto partial = store.Replace("slot.sav", AsBytes("twelve bytes"));
        ::setrlimit(RLIMIT_FSIZE, &orig);
        CHECK(partial == std::unexpected(VfsError::Io));
        CHECK((DiskText(d / "slot.sav") == "old" && EntriesOnDisk(d) == 1u));
#endif
        fs::create_directory(d / "dir");
        CHECK(store.Replace("dir", AsBytes("x")) == std::unexpected(VfsError::Denied));
        CHECK(EntriesOnDisk(d) == 2u);
    }

    // 4. Symlinks refused & file hides lower directory.
    {
        const auto d = root / "links";
        WriteTextFile(d / "outside/secret", "secret");
        auto saves = platform::WritableDirectory::OpenRoot(d / "store");
        REQUIRE(saves);
        auto& store = **saves;
        std::error_code ec;
        fs::create_symlink(d / "outside/secret", d / "store/link", ec);
        bool ok = !ec;
        if (ok) {
            fs::create_directory_symlink(d / "outside", d / "store/dirlink", ec);
            ok = !ec;
        }
#if !defined(_WIN32)
        REQUIRE(ok);
#endif
        if (ok) {
            CHECK(store.Stat("link") == std::unexpected(VfsError::Denied));
            CHECK(store.Stat("link/below") == std::unexpected(VfsError::Denied));
            CHECK(store.Open("dirlink/secret") == std::unexpected(VfsError::Denied));
            CHECK(store.Replace("dirlink/new", AsBytes("planted")) == std::unexpected(VfsError::Denied));
            CHECK_FALSE(fs::exists(d / "outside/new"));
            CHECK(Lists(store.List(""), {}));
            CHECK(store.Replace("link", AsBytes("mine")).has_value());
            CHECK((DiskText(d / "outside/secret") == "secret" && DiskText(d / "store/link") == "mine" &&
                   !fs::is_symlink(d / "store/link")));
            fs::create_directory_symlink(d / "outside", d / "linked-store");
            CHECK(platform::WritableDirectory::OpenRoot(d / "linked-store") == std::unexpected(VfsError::Denied));
        }

        const auto h = root / "hides";
        auto made = platform::WritableDirectory::OpenRoot(h);
        REQUIRE(made);
        const std::shared_ptr<platform::WritableDirectory> hs = std::move(*made);
        CHECK(hs->Replace("a", AsBytes("f")).has_value());
        CHECK(hs->Stat("a/x") == std::unexpected(VfsError::NotFound));
        CHECK(hs->Replace("a/y", AsBytes("y")) == std::unexpected(VfsError::Denied));
        const auto dir = platform::MakeDirectoryMount(h);
        CHECK((dir && (*dir)->Stat("a/x") == std::unexpected(VfsError::NotFound)));
        Vfs vfs;
        const auto lower = vfs.Add(*io::MakeMemoryMount({{"a/x", {byte{1}}}}), 0);
        vfs.Add(hs, 1);
        CHECK(vfs.Resolve("a/x") == std::unexpected(VfsError::NotFound));
        const auto report = vfs.Overlaps();
        const std::vector<Vfs::Overlap> expected_overlaps{{"a/x", {lower}, std::unexpected(VfsError::NotFound)}};
        CHECK((report && *report == expected_overlaps));
    }
}

TEST_CASE("foundation_host_files_and_path_confinement") {
    const fixtures::TemporaryDirectory tmp;
    const auto root = tmp.Path();
    const auto path = root / "slots/manual";
    platform::ReplaceFile(path, "old");
    platform::ReplaceFile(path, "new data");
    CHECK(platform::ReadFile(path, 8u) == "new data");
    CHECK_THROWS_AS(platform::ReadFile(path, 7u), std::runtime_error);
    CHECK_THROWS_AS(platform::ReadFile(root / "missing", 8u), std::runtime_error);
    std::error_code ec;
    fs::create_symlink(path, root / "link", ec);
#if !defined(_WIN32)
    REQUIRE_FALSE(ec);
#endif
    if (!ec) CHECK_THROWS_AS(platform::ReadFile(root / "link", 8u), std::runtime_error);
    CHECK_THROWS_AS(platform::ReplaceFile(root / "slots", "invalid"), std::runtime_error);
    CHECK(platform::ReadFile(path, 8u) == "new data");

    WriteTextFile(root / "outside/secret", "top-secret");
    auto saves = platform::WritableDirectory::OpenRoot(root / "store");
    REQUIRE(saves);
    auto& store = **saves;
    REQUIRE(store.Replace("sub/inside.sav", AsBytes("ok")).has_value());

    for (const std::string_view bad : {"../outside/secret", "/etc/passwd", ".", ""}) {
        CHECK(store.Stat(bad) == std::unexpected(VfsError::InvalidPath));
        CHECK(store.Open(bad) == std::unexpected(VfsError::InvalidPath));
    }
    for (const std::string_view bad : {"../outside", "/etc", ".", "sub/"}) {
        CHECK(store.List(bad) == std::unexpected(VfsError::InvalidPath));
    }
    CHECK(store.Stat("SUB/INSIDE.SAV;1")->size == 2u);
    CHECK((*store.Open("SUB/INSIDE.SAV;1"))->size() == 2u);

    auto rh = platform::backend::OpenRoot(root / "store", platform::backend::RootAccess::Read);
    REQUIRE(rh);
    for (const std::string_view bad : {"..", ".", "sub//nested", "sub/", "/etc"})
        CHECK(platform::backend::OpenDirectory(*rh, bad) == std::unexpected(VfsError::Denied));
    for (const std::string_view bad : {"../outside/secret", "/etc/passwd", "."})
        CHECK(platform::backend::OpenFile(*rh, bad) == std::unexpected(VfsError::Denied));
    for (const std::string_view bad :
         {"/sub/inside.sav", "sub//inside.sav", "sub/./inside.sav", "sub/../sub/inside.sav"})
        CHECK(platform::backend::OpenRelative(*rh, bad) == std::unexpected(VfsError::Denied));
    for (const std::string_view bad : {"../outside/secret", "/etc/passwd"})
        CHECK(platform::backend::StatEntry(*rh, bad) == std::unexpected(VfsError::Denied));
}

TEST_CASE("platform::MakeIsoMount and MakeSourceMount support 2048/2336/2352, CUE, ZIP, folders, and security") {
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
        Vfs vfs;
        vfs.Add(*mount);
        CHECK(ReadAll(vfs, "DATA/CONFIG.TXT;1") == "alpha-beta");
        CHECK(ReadAll(vfs, "data/config.txt") == "alpha-beta");
        CHECK(vfs.Stat("data")->directory);
        auto st = vfs.Stat("media/clip.str");
        REQUIRE(st);
        if (fmt == SectorFormat::Iso2048) {
            CHECK(st->size == 2u * kIsoSectorBytes);
        } else {
            CHECK(st->size == 2u * kMode2SectorBytes);
            auto src = vfs.Open("media/clip.str");
            REQUIRE(src);
            std::array<byte, kMode2SectorBytes> s0{};
            std::array<byte, kMode2SectorBytes> s1{};
            REQUIRE((io::ReadExact(**src, 0u, s0) && io::ReadExact(**src, kMode2SectorBytes, s1)));
            CHECK((s0[2] == byte{0x24} && std::memcmp(s0.data() + 8u, "STREAM-SEC0", 11u) == 0 &&
                   std::memcmp(s1.data() + 8u, "STREAM-SEC1", 11u) == 0));
        }
    }

    WriteTextFile(root / "image.cue", "FILE \"DISC_2352.BIN\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
    auto cue_m = platform::MakeIsoMount(root / "image.cue");
    REQUIRE(cue_m);
    CHECK(ReadAll(**cue_m, "data/config.txt") == "alpha-beta");

    // Verify MakeIsoMount on Mode 2/2352 never eagerly reads untouched file data sectors at mount time.
    {
        struct CountingByteSource final : io::ByteSource {
            std::vector<byte> data;
            mutable std::vector<std::pair<u64, u64>> read_spans;

            explicit CountingByteSource(std::vector<byte> bytes) : data(std::move(bytes)) {}
            u64 size() const noexcept override { return data.size(); }
            Expected<usize, io::ReadError> ReadAt(u64 offset, MutByteSpan out) const override {
                if (offset > data.size()) return std::unexpected(io::ReadError::OutOfRange);
                const usize take = std::min<usize>(out.size(), data.size() - static_cast<usize>(offset));
                if (take > 0u) {
                    read_spans.emplace_back(offset, offset + take);
                    std::memcpy(out.data(), data.data() + offset, take);
                }
                return take;
            }
        };

        auto raw_img = BuildSyntheticImage(entries, SectorFormat::Mode22352);
        auto backing = std::make_shared<CountingByteSource>(std::move(raw_img));
        std::vector<platform::IsoFileRecord> recs;
        auto lazy_m = platform::MakeIsoMount(backing, &recs);
        REQUIRE(lazy_m);
        REQUIRE(!recs.empty());
        for (const auto& rec : recs) {
            const u64 file_sectors = std::max<u64>(1u, (u64{rec.size} + kIsoSectorBytes - 1u) / kIsoSectorBytes);
            const u64 file_begin = u64{rec.lba} * kRawSectorBytes;
            const u64 file_end = (u64{rec.lba} + file_sectors) * kRawSectorBytes;
            for (const auto& [read_begin, read_end] : backing->read_spans) {
                CHECK_FALSE((read_begin < file_end && read_end > file_begin));
            }
        }
        CHECK(ReadAll(**lazy_m, "data/config.txt") == "alpha-beta");
    }

    // Archive (.zip), extracted folder with raw 2352->2336 normalization, and hybrid folder.
    fixtures::WriteStoredZipText(root / "archive.zip", {{"ASSETS/HELLO.TXT", "from-zip"}});
    auto zm = platform::MakeSourceMount(root / "archive.zip");
    REQUIRE(zm);
    CHECK(ReadAll(**zm, "assets/hello.txt") == "from-zip");

    const auto folder = root / "extracted";
    WriteTextFile(folder / "SUB/INFO.TXT;1", "folder-text");
    std::vector<byte> raw_stream(2u * kRawSectorBytes, byte{0});
    for (usize s = 0u; s < 2u; ++s) {
        byte* dst = raw_stream.data() + s * kRawSectorBytes;
        std::memcpy(dst, kRawSync.data(), kRawSync.size());
        const std::array<byte, 8> sub = {byte{0x01}, byte{0x01}, byte{0x24}, byte{0x01},
                                         byte{0x01}, byte{0x01}, byte{0x24}, byte{0x01}};
        std::memcpy(dst + 16u, sub.data(), sub.size());
        dst[24u] = static_cast<byte>(0xA0u + s);
    }
    WriteBinaryFile(folder / "MEDIA/AUDIO.STR", raw_stream);
    auto dm = platform::MakeSourceMount(folder);
    REQUIRE(dm);
    Vfs dvfs;
    dvfs.Add(*dm);
    CHECK(ReadAll(dvfs, "sub/info.txt") == "folder-text");
    CHECK(dvfs.Stat("media/audio.str")->size == 2u * kMode2SectorBytes);
    std::array<byte, kMode2SectorBytes> sec{};
    REQUIRE(io::ReadExact(**dvfs.Open("media/audio.str"), kMode2SectorBytes, sec));
    CHECK((sec[2] == byte{0x24} && sec[8] == byte{0xA1}));

    const auto hybrid = root / "hybrid";
    WriteBinaryFile(hybrid / "base.iso", BuildSyntheticImage({{"DATA/BASE.TXT", "image-base", false},
                                                              {"DATA/OVERRIDE.TXT", "image-old", false}},
                                                             SectorFormat::Iso2048));
    WriteTextFile(hybrid / "DATA/OVERRIDE.TXT", "loose-new");
    WriteTextFile(hybrid / "DATA/EXTRA.TXT", "loose-extra");
    Vfs hvfs;
    auto ids = platform::MountSourceIntoVfs(hvfs, hybrid, 10);
    REQUIRE((ids && ids->size() == 2u));
    CHECK((ReadAll(hvfs, "data/base.txt") == "image-base" && ReadAll(hvfs, "data/override.txt") == "loose-new" &&
           ReadAll(hvfs, "data/extra.txt") == "loose-extra"));
    CHECK(hvfs.Stat("base.iso") == std::unexpected(VfsError::NotFound));
    auto hsingle = platform::MakeSourceMount(hybrid);
    REQUIRE(hsingle);
    CHECK((ReadAll(**hsingle, "data/base.txt") == "image-base" &&
           ReadAll(**hsingle, "data/override.txt") == "loose-new"));

    // CUE masquerading and path escapes.
    const auto cdir = root / "cue_dir";
    const auto img = BuildSyntheticImage({{"DATA/OK.TXT", "safe", false}}, SectorFormat::Iso2048);
    WriteBinaryFile(root / "outside/target.bin", img);
    WriteBinaryFile(cdir / "disc.bin", img);
    WriteBinaryFile(cdir / "sub/track.bin", img);

    WriteTextFile(cdir / "not_a_cue.txt", "FILE \"disc.bin\" BINARY\n  TRACK 01 MODE1/2048\n");
    CHECK(platform::MakeIsoMount(cdir / "not_a_cue.txt") == std::unexpected(VfsError::Corrupt));
    CHECK(platform::ResolveCueTrackPath(cdir / "not_a_cue.txt") == std::unexpected(VfsError::InvalidPath));

    for (const auto& [name, target] : std::array<std::pair<const char*, const char*>, 4>{{
             {"traversal.cue", "../outside/target.bin"},
             {"absolute.cue", "/etc/passwd"},
             {"dot.cue", "./disc.bin"},
             {"empty_seg.cue", "sub//track.bin"},
         }}) {
        WriteTextFile(cdir / name, std::string("FILE \"") + target + "\" BINARY\n");
        CHECK(platform::MakeIsoMount(cdir / name) == std::unexpected(VfsError::InvalidPath));
        CHECK(platform::ResolveCueTrackPath(cdir / name) == std::unexpected(VfsError::InvalidPath));
    }

    std::error_code ec;
    fs::create_symlink(root / "outside/target.bin", cdir / "sym_track.bin", ec);
    if (!ec) {
        WriteTextFile(cdir / "sym_file.cue", "FILE \"sym_track.bin\" BINARY\n");
        CHECK(platform::MakeIsoMount(cdir / "sym_file.cue") == std::unexpected(VfsError::Denied));
        CHECK(platform::ResolveCueTrackPath(cdir / "sym_file.cue") == std::unexpected(VfsError::Denied));
    }
    ec.clear();
    fs::create_directory_symlink(root / "outside", cdir / "sym_sub", ec);
    if (!ec) {
        WriteTextFile(cdir / "sym_dir.cue", "FILE \"sym_sub/target.bin\" BINARY\n");
        CHECK(platform::MakeIsoMount(cdir / "sym_dir.cue") == std::unexpected(VfsError::Denied));
        CHECK(platform::ResolveCueTrackPath(cdir / "sym_dir.cue") == std::unexpected(VfsError::Denied));
    }

    WriteTextFile(cdir / "valid_sub.cue", "FILE \"SUB\\TRACK.BIN\" BINARY\n");
    auto valid_cue = platform::MakeIsoMount(cdir / "valid_sub.cue");
    REQUIRE(valid_cue);
    CHECK(ReadAll(**valid_cue, "data/ok.txt") == "safe");
}

#if defined(ENGINE_PLATFORM_HAS_ZIP)
TEST_CASE("foundation_host_zip_mount") {
    const fixtures::TemporaryDirectory tmp;
    const auto root = tmp.Path();

    // 1. Reads and overlay.
    MakeZip(root / "base.zip",
            {{"BIN/FIELD.DAT", "base-field"}, {"bin/world.dat", std::string(5000, 'w')}, {"docs/", ""}});
    MakeZip(root / "mod.zip", {{"bin/field.dat", "mod-field"}});
    auto base = platform::MakeZipMount(root / "base.zip");
    auto mod = platform::MakeZipMount(root / "mod.zip");
    REQUIRE((base && mod));
    Vfs vfs;
    vfs.Add(*base);
    vfs.Add(*mod);
    CHECK(ReadAll(vfs, "Bin/Field.DAT;1") == "mod-field");
    CHECK(vfs.Stat("bin/world.dat")->size == 5000u);
    std::array<byte, 8> out{};
    CHECK((vfs.ReadRange("bin/world.dat", 4996u, out) == 4u && out[0] == byte{'w'}));
    CHECK(Lists(vfs.List("bin"), {{"field.dat", false}, {"world.dat", false}}));

    // 2. Rejected archives (corrupt, truncated, missing, denied, escape, ambiguous, limits, encrypted).
    WriteTextFile(root / "noise.zip", "this is not a zip archive at all");
    CHECK(platform::MakeZipMount(root / "noise.zip") == std::unexpected(VfsError::Corrupt));
    MakeZip(root / "whole.zip", {{"a", "aaaa"}, {"b", "bbbb"}});
    const auto whole = DiskText(root / "whole.zip");
    WriteTextFile(root / "cut.zip", std::string_view(whole).substr(0u, whole.size() - 10u));
    CHECK(platform::MakeZipMount(root / "cut.zip") == std::unexpected(VfsError::Corrupt));
    CHECK(platform::MakeZipMount(root / "missing.zip") == std::unexpected(VfsError::NotFound));
  #if !defined(_WIN32)
    fs::permissions(root / "whole.zip", fs::perms::none);
    if (::geteuid() != 0) CHECK(platform::MakeZipMount(root / "whole.zip") == std::unexpected(VfsError::Denied));
    fs::permissions(root / "whole.zip", fs::perms::owner_read);
  #endif
    MakeZip(root / "escape.zip", {{"../evil", "x"}});
    CHECK(platform::MakeZipMount(root / "escape.zip") == std::unexpected(VfsError::InvalidPath));
    MakeZip(root / "twice.zip", {{"a.txt", "1"}, {"A.TXT", "2"}});
    CHECK(platform::MakeZipMount(root / "twice.zip") == std::unexpected(VfsError::Ambiguous));

    MakeZip(root / "big.zip", {{"big", std::string(100, 'x'), true}});
    CHECK(platform::MakeZipMount(root / "big.zip", {.max_file_size = 99}) == std::unexpected(VfsError::TooLarge));
    CHECK(platform::MakeZipMount(root / "big.zip", {.max_total_size = 99}) == std::unexpected(VfsError::TooLarge));
    CHECK(platform::MakeZipMount(root / "big.zip", {.max_ratio = 1}).has_value());
    MakeZip(root / "bomb.zip", {{"zeros", std::string(1 << 20, '\0')}});
    CHECK(platform::MakeZipMount(root / "bomb.zip", {.max_ratio = 100}) == std::unexpected(VfsError::TooLarge));
    CHECK(platform::MakeZipMount(root / "bomb.zip", {.max_ratio = 2000}).has_value());
    MakeZip(root / "dense.zip", {{"d", "123456789012345678901"}});
    const auto packed = PackedSize(root / "dense.zip");
    CHECK((packed < 21u && packed * 2u > 21u));
    CHECK(platform::MakeZipMount(root / "dense.zip", {.max_ratio = 1}) == std::unexpected(VfsError::TooLarge));
    CHECK(platform::MakeZipMount(root / "dense.zip", {.max_ratio = 2}).has_value());

    MakeZip(root / "locked.zip", {{"secret", std::string(64, 'h')}});
    auto locked = DiskText(root / "locked.zip");
    for (const auto& [sig, flg] : {std::pair{std::string_view("PK\3\4", 4), 6u}, {std::string_view("PK\1\2", 4), 8u}})
        for (auto at = locked.find(sig); at != std::string::npos; at = locked.find(sig, at + 1u)) locked[at + flg] |= 1;
    WriteTextFile(root / "locked.zip", locked);
    CHECK(platform::MakeZipMount(root / "locked.zip") == std::unexpected(VfsError::Denied));

    // 3. Damaged entry CRC mismatch.
    MakeZip(root / "crc.zip", {{"data", "PAYLOAD-PAYLOAD", true}});
    auto crc_b = DiskText(root / "crc.zip");
    crc_b[crc_b.find("PAYLOAD-PAYLOAD")] = 'X';
    WriteTextFile(root / "crc.zip", crc_b);
    auto crc_m = platform::MakeZipMount(root / "crc.zip");
    REQUIRE(crc_m);
    CHECK((*crc_m)->Open("data") == std::unexpected(VfsError::Corrupt));

    // 4. Independent mounts across ReplaceFile + concurrent reads.
    {
        const auto path = root / "hot.zip";
        std::string first(100000u, '\0');
        u32 st = 0x1234abcd;
        for (char& ch : first) {
            st = st * 1664525u + 1013904223u;
            ch = static_cast<char>(st >> 24);
        }
        const std::string second(100000u, 'b');
        MakeZip(path, {{"entry", first}});
        REQUIRE(PackedSize(path) > 32768u);
        Vfs old_w;
        Vfs new_w;
        auto m1 = platform::MakeZipMount(path);
        auto m2 = platform::MakeZipMount(path);
        REQUIRE((m1 && m2));
        const auto id1 = old_w.Add(std::move(*m1));
        const auto id2 = new_w.Add(std::move(*m2));
        CHECK(ReadAll(new_w, "entry") == first);
        REQUIRE(new_w.Remove(id2));
        CHECK(ReadAll(old_w, "entry") == first);
        MakeZip(root / "update", {{"entry", second}});
        platform::ReplaceFile(path, DiskText(root / "update"));
        auto m3 = platform::MakeZipMount(path);
        REQUIRE(m3);
        new_w.Add(std::move(*m3));
        std::latch ready{4};
        std::array<bool, 4> matched{};
        {
            std::vector<std::jthread> workers;
            workers.reserve(matched.size());
            for (bool& res : matched) {
                workers.emplace_back([&] {
                    ready.arrive_and_wait();
                    res = ReadAll(old_w, "entry") == first && ReadAll(new_w, "entry") == second;
                });
            }
        }
        for (bool res : matched) CHECK(res);
        REQUIRE(old_w.Remove(id1));
        CHECK(ReadAll(new_w, "entry") == second);
    }

    // 5. Unix symlink entries skipped.
    {
        const auto path = root / "links.zip";
        MakeZip(path, {{"link", "msg"}, {"msg", "text"}});
        auto b = DiskText(path);
        const auto p1 = b.find("PK\1\2");
        const auto p2 = b.find("PK\1\2", p1 + 1u);
        REQUIRE((p1 != std::string::npos && p2 != std::string::npos));
        b[p1 + 5u] = 3;
        b[p2 + 5u] = 3;
        core::StoreLe(b.data() + p1 + 40u, u16{0120777});
        core::StoreLe(b.data() + p2 + 40u, u16{0600});
        WriteTextFile(path, b);
        auto m = platform::MakeZipMount(path);
        REQUIRE(m);
        Vfs fv;
        fv.Add(std::move(*m));
        CHECK(fv.Stat("link") == std::unexpected(VfsError::NotFound));
        CHECK(ReadAll(fv, "msg") == "text");
    }

    // 6. Streaming data descriptor + local ZIP64 + full ZIP64.
    {
        MakeZip(root / "plain", {{"msg", "text", true}});
        const auto plain = DiskText(root / "plain");
        const auto dir = plain.find("PK\1\2");
        REQUIRE(dir != std::string::npos);
        const auto check_mem = [](const std::string& bytes) {
            auto m = io::MakeZipMount(std::make_shared<io::MemorySource>(AsBytes(bytes)));
            REQUIRE(m);
            Vfs fv;
            fv.Add(std::move(*m));
            CHECK(ReadAll(fv, "msg") == "text");
        };
        auto streamed = plain;
        streamed[6] |= 8;
        streamed[dir + 8u] |= 8;
        streamed.insert(dir, "PK\7\10" + plain.substr(14u, 12u));
        streamed.replace(14u, 12u, 12u, '\0');
        core::StoreLe(streamed.data() + streamed.size() - 6u, static_cast<u32>(dir + 16u));
        check_mem(streamed);

        auto local = plain;
        local[4] = 45;
        local[dir + 6u] = 45;
        local.replace(18u, 8u, 8u, '\xff');
        local[28] = 20;
        const auto ex = 33u;
        local.insert(ex, 20u, '\0');
        local[ex] = 1;
        local[ex + 2u] = 16;
        core::StoreLe(local.data() + ex + 4u, u64{4});
        core::StoreLe(local.data() + ex + 12u, u64{4});
        core::StoreLe(local.data() + local.size() - 6u, static_cast<u32>(dir + 20u));
        check_mem(local);

        auto wide = plain.substr(0u, plain.size() - 22u);
        const auto app64 = [&](u64 v) {
            wide.append(8u, '\0');
            core::StoreLe(wide.data() + wide.size() - 8u, v);
        };
        wide.replace(dir + 20u, 8u, 8u, '\xff');
        wide.replace(dir + 42u, 4u, 4u, '\xff');
        wide[dir + 30u] = 28;
        wide.append("\1\0\30\0", 4u);
        app64(4u);
        app64(4u);
        app64(0u);
        const auto end = wide.size();
        wide += "PK\6\6";
        app64(44u);
        wide.append("\55\0\55\0", 4u);
        app64(0u);
        app64(1u);
        app64(1u);
        app64(end - dir);
        app64(dir);
        wide.append("PK\6\7\0\0\0\0", 8u);
        app64(end);
        wide.append("\1\0\0\0PK\5\6\0\0\0\0", 12u);
        wide.append(12u, '\xff');
        wide.append(2u, '\0');
        check_mem(wide);
    }

  #if !defined(__EMSCRIPTEN__)
    // 7. Zstd method 93 roundtrip & corrupt payload.
    {
        std::string payload;
        for (int i = 0; i < 64; ++i) payload += "zstd_zip_method_93_roundtrip_payload_";
        const auto comp = io::ZstdCompress(AsBytes(payload), 3);
        REQUIRE((comp && !comp->empty()));
        const auto crc = static_cast<u32>(
            ::crc32(0u, reinterpret_cast<const Bytef*>(payload.data()), static_cast<uInt>(payload.size())));
        const auto write_zstd = [&](const fs::path& p, ByteSpan body) {
            std::vector<byte> zout;
            std::vector<byte> zcd;
            AppendZipLocalAndCd(zout, zcd, "data/story.bin", body, static_cast<u32>(payload.size()), crc, 63u, 93u, 0u);
            const auto off = static_cast<u32>(zout.size());
            AppendEocd(zout, zcd, 1u, off);
            WriteBinaryFile(p, zout);
        };
        write_zstd(root / "zstd_good.zip", *comp);
        const auto gm = platform::MakeZipMount(root / "zstd_good.zip");
        REQUIRE(gm);
        CHECK((*gm)->Stat("data/story.bin")->size == payload.size());
        CHECK(io::ReadText(**gm, "data/story.bin", payload.size() + 64u) == payload);

        auto bad = *comp;
        bad[bad.size() / 2u] ^= byte{0xFFu};
        write_zstd(root / "zstd_bad.zip", bad);
        const auto bm = platform::MakeZipMount(root / "zstd_bad.zip");
        REQUIRE(bm);
        CHECK(io::ReadText(**bm, "data/story.bin", payload.size() + 64u) == std::unexpected(VfsError::Corrupt));
    }
  #endif

    // 8. Hardening: directory budget before alloc, 70 MiB MovieCapable, bounded 64 KiB streaming STORE, mid-payload
    // corruption.
    {
        MakeZip(root / "cd_budget.zip", {{"a.txt", "alpha", true}, {"b.txt", "beta", true}});
        CHECK(platform::MakeZipMount(root / "cd_budget.zip", {.max_directory_bytes = 32u}) ==
              std::unexpected(VfsError::TooLarge));

        auto huge_cd = std::make_shared<SyntheticStoreZipSource>("movie.webm", 128u * 1024u, 0x5Au, std::nullopt,
                                                                 u32{128u * 1024u * 1024u});
        CHECK(io::MakeZipMount(huge_cd, {.max_directory_bytes = 65536u}) == std::unexpected(VfsError::TooLarge));
        CHECK(huge_cd->total_bytes_read <= 65557u);

        constexpr u64 kMovie = u64{70} * core::kBytesPerMiB;
        auto movie_src = std::make_shared<SyntheticStoreZipSource>("assets/movies/intro.webm", kMovie, 0xA5u);
        CHECK(io::MakeZipMount(movie_src).has_value());
        auto mm = io::MakeZipMount(movie_src, io::ZipLimits::MovieCapable());
        REQUIRE(mm);
        CHECK((*mm)->Stat("assets/movies/intro.webm")->size == kMovie);
        movie_src->max_single_read = 0u;
        auto op = (*mm)->Open("assets/movies/intro.webm");
        REQUIRE(op);
        CHECK(((*op)->size() == kMovie && movie_src->max_single_read <= 65536u));
        std::array<byte, 16> s{};
        for (const u64 off : {u64{0}, u64{35} * core::kBytesPerMiB, kMovie - 16u}) {
            CHECK((*op)->ReadAt(off, s) == 16u);
            CHECK(s[0] == byte{0xA5u});
        }

        auto corrupt_mid = std::make_shared<SyntheticStoreZipSource>("assets/movies/corrupt.webm", u64{512} * 1024u,
                                                                     0x3Cu, u64{256} * 1024u);
        auto cm = io::MakeZipMount(corrupt_mid);
        REQUIRE(cm);
        CHECK((*cm)->Open("assets/movies/corrupt.webm") == std::unexpected(VfsError::Corrupt));
    }

    // 9. ZipLimits::ModArchive() has zero artificial entry/size caps while explicit bounded ZipLimits still enforce.
    {
        constexpr auto kModLimits = io::ZipLimits::ModArchive();
        CHECK(kModLimits.max_entries == std::numeric_limits<usize>::max());
        CHECK(kModLimits.max_file_size == std::numeric_limits<u64>::max());
        CHECK(kModLimits.max_total_size == std::numeric_limits<u64>::max());
        CHECK(kModLimits.max_ratio == 0u);
        CHECK(kModLimits.max_directory_bytes == std::numeric_limits<usize>::max());

        io::ZipLimits explicit_cap{};
        explicit_cap.max_entries = 8192u;
        explicit_cap.max_total_size = u64{256} * core::kBytesPerMiB;

        auto build_entry_count_zip = [](usize file_count, usize dir_count) {
            std::vector<byte> out;
            std::vector<byte> cd;
            out.reserve((file_count + dir_count) * 48u);
            cd.reserve((file_count + dir_count) * 64u);
            const std::string one = "x";
            const auto one_crc = static_cast<u32>(
                ::crc32(0u, reinterpret_cast<const Bytef*>(one.data()), static_cast<uInt>(one.size())));
            for (usize i = 0u; i < file_count; ++i) {
                const std::string name = "f" + std::to_string(i) + ".txt";
                const auto off = static_cast<u32>(out.size());
                AppendZipLocalAndCd(out, cd, name, AsBytes(one), 1u, one_crc, 20u, 0u, off);
            }
            for (usize i = 0u; i < dir_count; ++i) {
                const std::string name = "d" + std::to_string(i) + "/";
                const auto off = static_cast<u32>(out.size());
                AppendZipLocalAndCd(out, cd, name, {}, 0u, 0u, 20u, 0u, off);
            }
            const auto cd_off = static_cast<u32>(out.size());
            AppendEocd(out, cd, static_cast<u16>(file_count + dir_count), cd_off);
            return std::make_shared<io::MemorySource>(std::move(out));
        };

        // ModArchive() accepts > 8,192 entries; explicit bounded ZipLimits still rejects 8,193 entries.
        CHECK(io::MakeZipMount(build_entry_count_zip(4096u, 4096u), kModLimits).has_value());
        CHECK(io::MakeZipMount(build_entry_count_zip(4096u, 4097u), kModLimits).has_value());
        CHECK(io::MakeZipMount(build_entry_count_zip(4096u, 4097u), explicit_cap) ==
              std::unexpected(VfsError::TooLarge));

        // 256 MiB total size cap: 4 x 64 MiB = 256 MiB accepted; 4 x 64 MiB + 1 byte rejected.
        class SyntheticMultiStoreZipSource final : public io::ByteSource {
        public:
            explicit SyntheticMultiStoreZipSource(const std::vector<std::pair<std::string, u32>>& entries) {
                std::vector<byte> cd;
                u64 offset = 0u;
                for (const auto& [name, sz] : entries) {
                    std::vector<byte> local;
                    AppendZipLocalAndCd(local, cd, name, {}, sz, 0u, 20u, 0u, static_cast<u32>(offset));
                    PutLe32(cd, cd.size() - name.size() - 26u, sz);
                    offset += local.size() + sz;
                }
                m_cd_off = offset;
                AppendEocd(m_tail, cd, static_cast<u16>(entries.size()), static_cast<u32>(m_cd_off));
                m_total = m_cd_off + m_tail.size();
            }

            [[nodiscard]] u64 size() const noexcept override { return m_total; }

            [[nodiscard]] std::expected<usize, io::ReadError> ReadAt(u64 off, std::span<std::byte> out) const override {
                if (off > m_total) return std::unexpected(io::ReadError::OutOfRange);
                const usize n = static_cast<usize>(std::min<u64>(out.size(), m_total - off));
                std::memset(out.data(), 0, n);
                const u64 lo = std::max(off, m_cd_off);
                const u64 hi = std::min(off + n, m_cd_off + m_tail.size());
                if (lo < hi) {
                    std::memcpy(out.data() + static_cast<usize>(lo - off),
                                m_tail.data() + static_cast<usize>(lo - m_cd_off), static_cast<usize>(hi - lo));
                }
                return n;
            }

        private:
            std::vector<byte> m_tail;
            u64 m_cd_off = 0u;
            u64 m_total = 0u;
        };

        constexpr u32 k64MiB = static_cast<u32>(u64{64} * core::kBytesPerMiB);
        auto exact_256 = std::make_shared<SyntheticMultiStoreZipSource>(std::vector<std::pair<std::string, u32>>{
            {"a.bin", k64MiB}, {"b.bin", k64MiB}, {"c.bin", k64MiB}, {"d.bin", k64MiB}});
        CHECK(io::MakeZipMount(exact_256, kModLimits).has_value());

        auto over_256 = std::make_shared<SyntheticMultiStoreZipSource>(std::vector<std::pair<std::string, u32>>{
            {"a.bin", k64MiB}, {"b.bin", k64MiB}, {"c.bin", k64MiB}, {"d.bin", k64MiB}, {"e.bin", 1u}});
        CHECK(io::MakeZipMount(over_256, kModLimits).has_value());
        CHECK(io::MakeZipMount(over_256, explicit_cap) == std::unexpected(VfsError::TooLarge));
    }
}
#endif
