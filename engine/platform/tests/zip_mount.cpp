#include <engine/core/bytes.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/platform/zip/file_mount.hpp>

#include <array>
#include <cstdint>
#include <cstring>
#include <doctest/doctest.h>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <latch>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <zlib.h>

namespace {
namespace fs = std::filesystem;
using namespace core;
using io::VfsError;

struct File {
    std::string name;
    std::string data;
    bool stored = false;
};

void Push16(std::vector<u8>& out, u16 v) {
    out.push_back(static_cast<u8>(v & 0xFFu));
    out.push_back(static_cast<u8>((v >> 8u) & 0xFFu));
}

void Push32(std::vector<u8>& out, u32 v) {
    out.push_back(static_cast<u8>(v & 0xFFu));
    out.push_back(static_cast<u8>((v >> 8u) & 0xFFu));
    out.push_back(static_cast<u8>((v >> 16u) & 0xFFu));
    out.push_back(static_cast<u8>((v >> 24u) & 0xFFu));
}

std::vector<u8> RawDeflate(const std::string& input) {
    z_stream zs{};
    deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    std::vector<u8> out(deflateBound(&zs, static_cast<uLong>(input.size())) + 16u);
    zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(input.data()));
    zs.avail_in = static_cast<uInt>(input.size());
    zs.next_out = out.data();
    zs.avail_out = static_cast<uInt>(out.size());
    deflate(&zs, Z_FINISH);
    out.resize(zs.total_out);
    deflateEnd(&zs);
    return out;
}

void MakeZip(const fs::path& path, const std::vector<File>& files) {
    std::vector<u8> out;
    std::vector<u8> cd;
    for (const auto& f : files) {
        const auto local_off = static_cast<u32>(out.size());
        const auto crc = static_cast<u32>(
            ::crc32(0u, reinterpret_cast<const Bytef*>(f.data.data()), static_cast<uInt>(f.data.size())));
        std::vector<u8> payload;
        u16 method = 0u;
        if (f.stored || f.data.empty()) {
            payload.assign(f.data.begin(), f.data.end());
            method = 0u;
        } else {
            payload = RawDeflate(f.data);
            method = 8u;
        }
        const auto comp_sz = static_cast<u32>(payload.size());
        const auto uncomp_sz = static_cast<u32>(f.data.size());
        const auto name_len = static_cast<u16>(f.name.size());

        Push32(out, 0x04034B50u);
        Push16(out, 20u);
        Push16(out, 0x0800u);
        Push16(out, method);
        Push16(out, 0u);
        Push16(out, 0x0021u);
        Push32(out, crc);
        Push32(out, comp_sz);
        Push32(out, uncomp_sz);
        Push16(out, name_len);
        Push16(out, 0u);
        out.insert(out.end(), f.name.begin(), f.name.end());
        out.insert(out.end(), payload.begin(), payload.end());

        Push32(cd, 0x02014B50u);
        Push16(cd, 20u);
        Push16(cd, 20u);
        Push16(cd, 0x0800u);
        Push16(cd, method);
        Push16(cd, 0u);
        Push16(cd, 0x0021u);
        Push32(cd, crc);
        Push32(cd, comp_sz);
        Push32(cd, uncomp_sz);
        Push16(cd, name_len);
        Push16(cd, 0u);
        Push16(cd, 0u);
        Push16(cd, 0u);
        Push16(cd, 0u);
        Push32(cd, 0u);
        Push32(cd, local_off);
        cd.insert(cd.end(), f.name.begin(), f.name.end());
    }
    const auto cd_off = static_cast<u32>(out.size());
    const auto cd_sz = static_cast<u32>(cd.size());
    out.insert(out.end(), cd.begin(), cd.end());
    Push32(out, 0x06054B50u);
    Push16(out, 0u);
    Push16(out, 0u);
    Push16(out, static_cast<u16>(files.size()));
    Push16(out, static_cast<u16>(files.size()));
    Push32(out, cd_sz);
    Push32(out, cd_off);
    Push16(out, 0u);

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    ofs.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
}

std::string Disk(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

void Put(const fs::path& path, std::string_view bytes) {
    std::ofstream(path, std::ios::binary) << bytes;
}

u64 PackedSize(const fs::path& path) {
    const auto bytes = Disk(path);
    return core::ReadLe<u32>(std::span(bytes), 18).value_or(0);
}

// Sets the "encrypted" flag on every header, as a PKWARE-encrypted entry carries it.
void MarkEncrypted(const fs::path& path) {
    auto bytes = Disk(path);
    for (const auto& [signature, flags] :
         {std::pair{std::string_view("PK\3\4", 4), 6}, {std::string_view("PK\1\2", 4), 8}})
        for (auto at = bytes.find(signature); at != std::string::npos; at = bytes.find(signature, at + 1))
            bytes[at + static_cast<usize>(flags)] |= 1;
    Put(path, bytes);
}

std::string ReadAll(const io::Vfs& table, std::string_view path) {
    auto source = table.Open(path);
    if (!source) return "<error>";
    std::string out(static_cast<usize>((*source)->size()), '\0');
    const auto count = (*source)->ReadAt(0, std::as_writable_bytes(std::span(out)));
    return count && *count == out.size() ? out : "<short>";
}

void TestReadsAndOverlay(const fs::path& root) {
    MakeZip(root / "base.zip",
            {{"BIN/FIELD.DAT", "base-field"}, {"bin/world.dat", std::string(5000, 'w')}, {"docs/", ""}});
    MakeZip(root / "mod.zip", {{"bin/field.dat", "mod-field"}});
    auto base = platform::MakeZipMount(root / "base.zip");
    auto mod = platform::MakeZipMount(root / "mod.zip");
    CHECK((base.has_value() && mod.has_value()));
    if (!base || !mod) return;

    io::Vfs table;
    table.Add(*base);
    table.Add(*mod);
    CHECK(ReadAll(table, "Bin/Field.DAT;1") == "mod-field");
    CHECK(table.Stat("bin/world.dat")->size == 5000);
    std::array<std::byte, 8> out{};
    CHECK((table.ReadRange("bin/world.dat", 4996, out) == 4u && out[0] == std::byte{'w'}));
    const auto listed = table.List("bin");
    const std::vector<io::DirEntry> wanted{{"field.dat", false}, {"world.dat", false}};
    CHECK((listed && *listed == wanted));
}

void TestRejectedArchives(const fs::path& root) {
    Put(root / "noise.zip", "this is not a zip archive at all");
    CHECK(platform::MakeZipMount(root / "noise.zip") == std::unexpected(VfsError::Corrupt));
    MakeZip(root / "whole.zip", {{"a", "aaaa"}, {"b", "bbbb"}});
    const auto whole = Disk(root / "whole.zip");
    Put(root / "cut.zip", std::string_view(whole).substr(0, whole.size() - 10));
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
    MakeZip(root / "bomb.zip", {{"zeros", std::string(1 << 20, '\0')}});
    CHECK(platform::MakeZipMount(root / "bomb.zip", {.max_ratio = 100}) == std::unexpected(VfsError::TooLarge));
    CHECK(platform::MakeZipMount(root / "bomb.zip", {.max_ratio = 2000}).has_value());
    // 21 bytes packed below 21 but above 10.5: a ratio between 1 and 2 fails at 1 and passes at 2.
    MakeZip(root / "dense.zip", {{"d", "123456789012345678901"}});
    const auto packed = PackedSize(root / "dense.zip");
    CHECK((packed < 21 && packed * 2 > 21));
    CHECK(platform::MakeZipMount(root / "dense.zip", {.max_ratio = 1}) == std::unexpected(VfsError::TooLarge));
    CHECK(platform::MakeZipMount(root / "dense.zip", {.max_ratio = 2}).has_value());
    CHECK(platform::MakeZipMount(root / "big.zip", {.max_ratio = 1}).has_value()); // stored: exactly 1

    MakeZip(root / "locked.zip", {{"secret", std::string(64, 'h')}}); // deflated, so sizes may differ
    MarkEncrypted(root / "locked.zip");
    CHECK(platform::MakeZipMount(root / "locked.zip") == std::unexpected(VfsError::Denied));
}

void TestDamagedEntry(const fs::path& root) {
    MakeZip(root / "crc.zip", {{"data", "PAYLOAD-PAYLOAD", true}});
    auto bytes = Disk(root / "crc.zip");
    bytes[bytes.find("PAYLOAD-PAYLOAD")] = 'X';
    Put(root / "crc.zip", bytes);
    auto mount = platform::MakeZipMount(root / "crc.zip");
    CHECK(mount.has_value());
    if (mount) CHECK((*mount)->Open("data") == std::unexpected(VfsError::Corrupt));
}

void TestIndependentMounts(const fs::path& root) {
    const auto path = root / "hot.zip";
    std::string first(100000, '\0');
    // Keep the compressed stream long enough to cross several input blocks.
    u32 state = 0x1234abcd;
    for (auto& ch : first) {
        state = state * 1664525u + 1013904223u;
        ch = static_cast<char>(state >> 24);
    }
    const std::string second(100000, 'b');
    MakeZip(path, {{"entry", first}});
    REQUIRE(PackedSize(path) > 32768);
    io::Vfs old_world;
    io::Vfs new_world;
    auto old_archive = platform::MakeZipMount(path);
    auto duplicate = platform::MakeZipMount(path);
    REQUIRE(old_archive);
    REQUIRE(duplicate);
    const auto original = old_world.Add(std::move(*old_archive));
    const auto other = new_world.Add(std::move(*duplicate));
    CHECK(ReadAll(new_world, "entry") == first);
    REQUIRE(new_world.Remove(other));
    CHECK(ReadAll(old_world, "entry") == first);

    MakeZip(root / "update", {{"entry", second}});
    platform::ReplaceFile(path, Disk(root / "update"));
    auto updated = platform::MakeZipMount(path);
    REQUIRE(updated);
    new_world.Add(std::move(*updated));
    std::latch ready{4};
    std::array<bool, 4> matched{};
    {
        std::vector<std::jthread> workers;
        workers.reserve(matched.size());
        for (auto& result : matched) {
            workers.emplace_back([&] {
                ready.arrive_and_wait();
                result = ReadAll(old_world, "entry") == first && ReadAll(new_world, "entry") == second;
            });
        }
    }
    for (bool result : matched) CHECK(result);
    REQUIRE(old_world.Remove(original));
    CHECK(ReadAll(new_world, "entry") == second);
}

void TestLinkEntries(const fs::path& root) {
    const auto path = root / "links.zip";
    MakeZip(path, {{"link", "msg"}, {"msg", "text"}});
    auto bytes = Disk(path);
    const auto first = bytes.find("PK\1\2");
    REQUIRE(first != std::string::npos);
    const auto second = bytes.find("PK\1\2", first + 1);
    REQUIRE(second != std::string::npos);
    bytes[first + 5] = 3;
    bytes[second + 5] = 3;
    core::StoreLe(bytes.data() + first + 40, u16{0120777});
    core::StoreLe(bytes.data() + second + 40, u16{0600});
    Put(path, bytes);
    auto mounted = platform::MakeZipMount(path);
    REQUIRE(mounted);
    io::Vfs files;
    files.Add(std::move(*mounted));
    CHECK(files.Stat("link") == std::unexpected(VfsError::NotFound));
    CHECK(ReadAll(files, "msg") == "text");
}

void TestStreamingAndZip64(const fs::path& root) {
    MakeZip(root / "plain", {{"msg", "text", true}});
    const auto plain = Disk(root / "plain");
    const auto directory = plain.find("PK\1\2");
    REQUIRE(directory != std::string::npos);
    const auto read = [](const std::string& bytes) {
        auto source = std::make_shared<io::MemorySource>(std::as_bytes(std::span(bytes)));
        auto mount = io::MakeZipMount(source);
        REQUIRE(mount);
        io::Vfs files;
        files.Add(std::move(*mount));
        CHECK(ReadAll(files, "msg") == "text");
    };

    // A non-seeking writer records CRC and sizes after the content.
    auto streamed = plain;
    streamed[6] |= 8;
    streamed[directory + 8] |= 8;
    streamed.insert(directory, "PK\7\10" + plain.substr(14, 12));
    streamed.replace(14, 12, 12, '\0');
    core::StoreLe(streamed.data() + streamed.size() - 6, static_cast<u32>(directory + 16));
    read(streamed);

    // A force_zip64 writer can use a wide local header and a classic directory.
    auto local = plain;
    local[4] = 45;
    local[directory + 6] = 45;
    local.replace(18, 8, 8, '\xff');
    local[28] = 20;
    const auto extra = 30 + std::string_view("msg").size();
    local.insert(extra, 20, '\0');
    local[extra] = 1;
    local[extra + 2] = 16;
    core::StoreLe(local.data() + extra + 4, u64{4});
    core::StoreLe(local.data() + extra + 12, u64{4});
    core::StoreLe(local.data() + local.size() - 6, static_cast<u32>(directory + 20));
    read(local);

    // Encode all offsets, counts and sizes in the optional 64-bit records.
    auto wide = plain.substr(0, plain.size() - 22);
    const auto append = [&](u64 value) {
        wide.append(8, '\0');
        core::StoreLe(wide.data() + wide.size() - 8, value);
    };
    wide.replace(directory + 20, 8, 8, '\xff');
    wide.replace(directory + 42, 4, 4, '\xff');
    wide[directory + 30] = 28;
    wide.append("\1\0\30\0", 4);
    append(4);
    append(4);
    append(0);
    const auto end = wide.size();
    wide += "PK\6\6";
    append(44);
    wide.append("\55\0\55\0", 4);
    append(0);
    append(1);
    append(1);
    append(end - directory);
    append(directory);
    wide.append("PK\6\7\0\0\0\0", 8);
    append(end);
    wide.append("\1\0\0\0", 4);
    wide.append("PK\5\6\0\0\0\0", 8);
    wide.append(12, '\xff');
    wide.append(2, '\0');
    read(wide);
}

#if !defined(__EMSCRIPTEN__)
void TestZstdMethod93(const fs::path& root) {
    constexpr u16 kMethodZstd = 93u;
    std::string payload;
    for (int i = 0; i < 64; ++i) payload += "zstd_zip_method_93_roundtrip_payload_";
    const auto compressed =
        io::ZstdCompress(core::ByteSpan{reinterpret_cast<const byte*>(payload.data()), payload.size()}, 3);
    REQUIRE(compressed.has_value());
    REQUIRE(!compressed->empty());

    const auto build_zstd_zip = [&](const std::vector<byte>& body, u32 crc_override) {
        const std::string name = "data/story.bin";
        std::vector<u8> out;
        std::vector<u8> cd;
        const auto comp_sz = static_cast<u32>(body.size());
        const auto uncomp_sz = static_cast<u32>(payload.size());
        const auto name_len = static_cast<u16>(name.size());

        Push32(out, 0x04034B50u);
        Push16(out, 63u);
        Push16(out, 0x0800u);
        Push16(out, kMethodZstd);
        Push16(out, 0u);
        Push16(out, 0x0021u);
        Push32(out, crc_override);
        Push32(out, comp_sz);
        Push32(out, uncomp_sz);
        Push16(out, name_len);
        Push16(out, 0u);
        out.insert(out.end(), name.begin(), name.end());
        for (const byte b : body) out.push_back(static_cast<u8>(b));

        Push32(cd, 0x02014B50u);
        Push16(cd, 63u);
        Push16(cd, 63u);
        Push16(cd, 0x0800u);
        Push16(cd, kMethodZstd);
        Push16(cd, 0u);
        Push16(cd, 0x0021u);
        Push32(cd, crc_override);
        Push32(cd, comp_sz);
        Push32(cd, uncomp_sz);
        Push16(cd, name_len);
        Push16(cd, 0u);
        Push16(cd, 0u);
        Push16(cd, 0u);
        Push16(cd, 0u);
        Push32(cd, 0u);
        Push32(cd, 0u);
        cd.insert(cd.end(), name.begin(), name.end());

        const auto cd_off = static_cast<u32>(out.size());
        const auto cd_sz = static_cast<u32>(cd.size());
        out.insert(out.end(), cd.begin(), cd.end());
        Push32(out, 0x06054B50u);
        Push16(out, 0u);
        Push16(out, 0u);
        Push16(out, 1u);
        Push16(out, 1u);
        Push32(out, cd_sz);
        Push32(out, cd_off);
        Push16(out, 0u);
        return out;
    };

    const auto crc = static_cast<u32>(
        ::crc32(0u, reinterpret_cast<const Bytef*>(payload.data()), static_cast<uInt>(payload.size())));
    const auto good_bytes = build_zstd_zip(*compressed, crc);
    const auto good_path = root / "zstd_method93.zip";
    {
        std::ofstream ofs(good_path, std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(good_bytes.data()), static_cast<std::streamsize>(good_bytes.size()));
    }
    const auto mounted = platform::MakeZipMount(good_path);
    REQUIRE(mounted.has_value());
    const auto st = (*mounted)->Stat("data/story.bin");
    REQUIRE(st.has_value());
    CHECK(st->size == payload.size());
    const auto text = io::ReadText(**mounted, "data/story.bin", payload.size() + 64u);
    REQUIRE(text.has_value());
    CHECK(*text == payload);

    // Corrupt compressed payload fails with VfsError::Corrupt.
    auto bad_body = *compressed;
    bad_body[bad_body.size() / 2u] ^= byte{0xFFu};
    const auto bad_bytes = build_zstd_zip(bad_body, crc);
    const auto bad_path = root / "zstd_corrupt.zip";
    {
        std::ofstream ofs(bad_path, std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(bad_bytes.data()), static_cast<std::streamsize>(bad_bytes.size()));
    }
    const auto bad_mount = platform::MakeZipMount(bad_path);
    REQUIRE(bad_mount.has_value());
    const auto bad_read = io::ReadText(**bad_mount, "data/story.bin", payload.size() + 64u);
    REQUIRE_FALSE(bad_read.has_value());
    CHECK(bad_read.error() == VfsError::Corrupt);
}
#endif

// Synthetic zero-RAM-backing ByteSource holding a single valid STORE entry of arbitrary size (e.g. 70 MiB),
// with optional single-byte corruption at a chosen payload offset and ReadAt tracking.
class SyntheticStoreZipSource final : public io::ByteSource {
public:
    SyntheticStoreZipSource(std::string entry_name, u64 payload_size, u8 fill_byte,
                            Opt<u64> corrupt_payload_offset = std::nullopt, Opt<u32> fake_eocd_cd_size = std::nullopt)
        : m_payload_size(payload_size), m_fill_byte(fill_byte), m_corrupt_offset(corrupt_payload_offset) {
        u32 crc = 0u;
        {
            std::array<u8, 65536> blk{};
            blk.fill(fill_byte);
            u64 rem = payload_size;
            while (rem > 0u) {
                const auto chunk = static_cast<uInt>(std::min<u64>(rem, blk.size()));
                crc = static_cast<u32>(::crc32(crc, blk.data(), chunk));
                rem -= chunk;
            }
        }

        const auto name_len = static_cast<u16>(entry_name.size());
        const auto sz32 = static_cast<u32>(payload_size);
        Push32(m_local_hdr, 0x04034B50u);
        Push16(m_local_hdr, 20u);
        Push16(m_local_hdr, 0x0800u);
        Push16(m_local_hdr, 0u); // STORE
        Push16(m_local_hdr, 0u);
        Push16(m_local_hdr, 0x0021u);
        Push32(m_local_hdr, crc);
        Push32(m_local_hdr, sz32);
        Push32(m_local_hdr, sz32);
        Push16(m_local_hdr, name_len);
        Push16(m_local_hdr, 0u);
        m_local_hdr.insert(m_local_hdr.end(), entry_name.begin(), entry_name.end());

        m_payload_offset = m_local_hdr.size();
        m_cd_offset = m_payload_offset + payload_size;

        Push32(m_tail, 0x02014B50u);
        Push16(m_tail, 20u);
        Push16(m_tail, 20u);
        Push16(m_tail, 0x0800u);
        Push16(m_tail, 0u); // STORE
        Push16(m_tail, 0u);
        Push16(m_tail, 0x0021u);
        Push32(m_tail, crc);
        Push32(m_tail, sz32);
        Push32(m_tail, sz32);
        Push16(m_tail, name_len);
        Push16(m_tail, 0u);
        Push16(m_tail, 0u);
        Push16(m_tail, 0u);
        Push16(m_tail, 0u);
        Push32(m_tail, 0u);
        Push32(m_tail, 0u);
        m_tail.insert(m_tail.end(), entry_name.begin(), entry_name.end());

        const auto actual_cd_sz = static_cast<u32>(m_tail.size());
        const u32 eocd_cd_sz = fake_eocd_cd_size.value_or(actual_cd_sz);
        Push32(m_tail, 0x06054B50u);
        Push16(m_tail, 0u);
        Push16(m_tail, 0u);
        Push16(m_tail, 1u);
        Push16(m_tail, 1u);
        Push32(m_tail, eocd_cd_sz);
        Push32(m_tail, static_cast<u32>(m_cd_offset));
        Push16(m_tail, 0u);

        m_total_size = m_cd_offset + static_cast<u64>(m_tail.size());
    }

    [[nodiscard]] u64 size() const noexcept override { return m_total_size; }
    [[nodiscard]] u64 CdOffset() const noexcept { return m_cd_offset; }

    [[nodiscard]] std::expected<usize, io::ReadError> ReadAt(u64 offset, std::span<std::byte> out) const override {
        if (offset > m_total_size) return std::unexpected(io::ReadError::OutOfRange);
        const usize n = static_cast<usize>(std::min<u64>(static_cast<u64>(out.size()), m_total_size - offset));
        max_single_read = std::max(max_single_read, n);
        total_bytes_read += static_cast<u64>(n);
        if (offset < m_cd_offset + (m_tail.size() - 22u) && offset + n > m_cd_offset) {
            saw_cd_read = true;
        }

        std::memset(out.data(), m_fill_byte, n);
        CopyRegion(offset, out.first(n), 0u, m_local_hdr);
        CopyRegion(offset, out.first(n), m_cd_offset, m_tail);
        if (m_corrupt_offset) {
            const u64 bad_pos = m_payload_offset + *m_corrupt_offset;
            if (bad_pos >= offset && bad_pos < offset + static_cast<u64>(n)) {
                out[static_cast<usize>(bad_pos - offset)] ^= std::byte{0xFFu};
            }
        }
        return n;
    }

    mutable usize max_single_read = 0u;
    mutable u64 total_bytes_read = 0u;
    mutable bool saw_cd_read = false;

private:
    static void CopyRegion(u64 read_off, std::span<std::byte> dst, u64 reg_off, const std::vector<u8>& src) {
        const u64 lo = std::max(read_off, reg_off);
        const u64 hi = std::min(read_off + static_cast<u64>(dst.size()), reg_off + static_cast<u64>(src.size()));
        if (lo >= hi) return;
        std::memcpy(dst.data() + static_cast<usize>(lo - read_off), src.data() + static_cast<usize>(lo - reg_off),
                    static_cast<usize>(hi - lo));
    }

    std::vector<u8> m_local_hdr;
    std::vector<u8> m_tail;
    u64 m_payload_offset = 0u;
    u64 m_payload_size = 0u;
    u64 m_cd_offset = 0u;
    u64 m_total_size = 0u;
    u8 m_fill_byte = 0u;
    Opt<u64> m_corrupt_offset;
};

void TestHardeningDirectoryBudgetAndStreamingStore(const fs::path& root) {
    // (a) max_directory_bytes enforced BEFORE allocating central-directory memory.
    MakeZip(root / "cd_budget.zip", {{"a.txt", "alpha", true}, {"b.txt", "beta", true}});
    CHECK(platform::MakeZipMount(root / "cd_budget.zip", {.max_directory_bytes = 32u}) ==
          std::unexpected(VfsError::TooLarge));

    auto huge_cd_src = std::make_shared<SyntheticStoreZipSource>("movie.webm", 128u * 1024u, 0x5Au, std::nullopt,
                                                                 u32{128u * 1024u * 1024u});
    CHECK(io::MakeZipMount(huge_cd_src, {.max_directory_bytes = usize{64} * 1024u}) ==
          std::unexpected(VfsError::TooLarge));
    CHECK(huge_cd_src->total_bytes_read <= usize{65557});

    // (b) 64+ MiB movie limit support: default 64 MiB rejects a 70 MiB STORE entry; MovieCapable (256 MiB) accepts it.
    constexpr u64 kLargeMovieBytes = u64{70} * core::kBytesPerMiB;
    auto large_movie_src =
        std::make_shared<SyntheticStoreZipSource>("assets/movies/intro.webm", kLargeMovieBytes, 0xA5u);
    CHECK(io::MakeZipMount(large_movie_src) == std::unexpected(VfsError::TooLarge));

    auto movie_mount = io::MakeZipMount(large_movie_src, io::ZipLimits::MovieCapable());
    REQUIRE(movie_mount.has_value());
    CHECK((*movie_mount)->Stat("assets/movies/intro.webm")->size == kLargeMovieBytes);

    // (c) Streaming STORE entry reads: bounded 64 KiB CRC32 pre-verification + random-access sliced ByteSource.
    large_movie_src->max_single_read = 0u;
    auto opened = (*movie_mount)->Open("assets/movies/intro.webm");
    REQUIRE(opened.has_value());
    CHECK((*opened)->size() == kLargeMovieBytes);
    CHECK(large_movie_src->max_single_read <= usize{64} * 1024u);

    std::array<std::byte, 16> sample{};
    CHECK((*opened)->ReadAt(0u, sample) == 16u);
    CHECK(sample[0] == std::byte{0xA5u});
    CHECK((*opened)->ReadAt(kLargeMovieBytes - 16u, sample) == 16u);
    CHECK(sample[15] == std::byte{0xA5u});
    CHECK((*opened)->ReadAt(u64{35} * core::kBytesPerMiB, sample) == 16u);
    CHECK(sample[7] == std::byte{0xA5u});

    // (d) Corrupt byte in a skipped range of a STORE entry MUST be rejected at Open() before any byte is observed.
    constexpr u64 kSkippedTestBytes = u64{512} * 1024u;
    auto corrupt_mid_src = std::make_shared<SyntheticStoreZipSource>("assets/movies/corrupt.webm", kSkippedTestBytes,
                                                                     0x3Cu, u64{256} * 1024u);
    auto corrupt_mount = io::MakeZipMount(corrupt_mid_src);
    REQUIRE(corrupt_mount.has_value());
    CHECK((*corrupt_mount)->Open("assets/movies/corrupt.webm") == std::unexpected(VfsError::Corrupt));
}
} // namespace

TEST_CASE("foundation_host_zip_mount") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    TestReadsAndOverlay(root);
    TestRejectedArchives(root);
    TestDamagedEntry(root);
    TestIndependentMounts(root);
    TestLinkEntries(root);
    TestStreamingAndZip64(root);
#if !defined(__EMSCRIPTEN__)
    TestZstdMethod93(root);
#endif
    TestHardeningDirectoryBudgetAndStreamingStore(root);
}
