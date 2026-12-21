#include <foundation/base/bytes.hpp>
#include <foundation/base/types.hpp>
#include <foundation/host/files.hpp>
#include <foundation/host/zip_mount.hpp>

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
using namespace foundation;
using namespace foundation::types;
using io::vfs_error;

struct file {
    std::string name;
    std::string data;
    bool stored = false;
};

void push16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
}

void push32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
}

std::vector<std::uint8_t> raw_deflate(const std::string& input) {
    z_stream zs{};
    deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    std::vector<std::uint8_t> out(deflateBound(&zs, static_cast<uLong>(input.size())) + 16u);
    zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(input.data()));
    zs.avail_in = static_cast<uInt>(input.size());
    zs.next_out = out.data();
    zs.avail_out = static_cast<uInt>(out.size());
    deflate(&zs, Z_FINISH);
    out.resize(zs.total_out);
    deflateEnd(&zs);
    return out;
}

void make_zip(const fs::path& path, const std::vector<file>& files) {
    std::vector<std::uint8_t> out;
    std::vector<std::uint8_t> cd;
    for (const auto& f : files) {
        const auto local_off = static_cast<std::uint32_t>(out.size());
        const auto crc = static_cast<std::uint32_t>(
            ::crc32(0u, reinterpret_cast<const Bytef*>(f.data.data()), static_cast<uInt>(f.data.size())));
        std::vector<std::uint8_t> payload;
        std::uint16_t method = 0u;
        if (f.stored || f.data.empty()) {
            payload.assign(f.data.begin(), f.data.end());
            method = 0u;
        } else {
            payload = raw_deflate(f.data);
            method = 8u;
        }
        const auto comp_sz = static_cast<std::uint32_t>(payload.size());
        const auto uncomp_sz = static_cast<std::uint32_t>(f.data.size());
        const auto name_len = static_cast<std::uint16_t>(f.name.size());

        push32(out, 0x04034B50u);
        push16(out, 20u);
        push16(out, 0x0800u);
        push16(out, method);
        push16(out, 0u);
        push16(out, 0x0021u);
        push32(out, crc);
        push32(out, comp_sz);
        push32(out, uncomp_sz);
        push16(out, name_len);
        push16(out, 0u);
        out.insert(out.end(), f.name.begin(), f.name.end());
        out.insert(out.end(), payload.begin(), payload.end());

        push32(cd, 0x02014B50u);
        push16(cd, 20u);
        push16(cd, 20u);
        push16(cd, 0x0800u);
        push16(cd, method);
        push16(cd, 0u);
        push16(cd, 0x0021u);
        push32(cd, crc);
        push32(cd, comp_sz);
        push32(cd, uncomp_sz);
        push16(cd, name_len);
        push16(cd, 0u);
        push16(cd, 0u);
        push16(cd, 0u);
        push16(cd, 0u);
        push32(cd, 0u);
        push32(cd, local_off);
        cd.insert(cd.end(), f.name.begin(), f.name.end());
    }
    const auto cd_off = static_cast<std::uint32_t>(out.size());
    const auto cd_sz = static_cast<std::uint32_t>(cd.size());
    out.insert(out.end(), cd.begin(), cd.end());
    push32(out, 0x06054B50u);
    push16(out, 0u);
    push16(out, 0u);
    push16(out, static_cast<std::uint16_t>(files.size()));
    push16(out, static_cast<std::uint16_t>(files.size()));
    push32(out, cd_sz);
    push32(out, cd_off);
    push16(out, 0u);

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    ofs.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
}

std::string disk(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

void put(const fs::path& path, std::string_view bytes) {
    std::ofstream(path, std::ios::binary) << bytes;
}

std::uint64_t packed_size(const fs::path& path) {
    const auto bytes = disk(path);
    return base::read_le<std::uint32_t>(std::span(bytes), 18).value_or(0);
}

// Sets the "encrypted" flag on every header, as a PKWARE-encrypted entry carries it.
void mark_encrypted(const fs::path& path) {
    auto bytes = disk(path);
    for (const auto& [signature, flags] :
         {std::pair{std::string_view("PK\3\4", 4), 6}, {std::string_view("PK\1\2", 4), 8}})
        for (auto at = bytes.find(signature); at != std::string::npos; at = bytes.find(signature, at + 1))
            bytes[at + static_cast<std::size_t>(flags)] |= 1;
    put(path, bytes);
}

std::string read_all(const io::vfs& table, std::string_view path) {
    auto source = table.open(path);
    if (!source) return "<error>";
    std::string out(static_cast<std::size_t>((*source)->size()), '\0');
    const auto count = (*source)->read_at(0, std::as_writable_bytes(std::span(out)));
    return count && *count == out.size() ? out : "<short>";
}

void test_reads_and_overlay(const fs::path& root) {
    make_zip(root / "base.pk4",
             {{"BIN/FIELD.DAT", "base-field"}, {"bin/world.dat", std::string(5000, 'w')}, {"docs/", ""}});
    make_zip(root / "mod.zip", {{"bin/field.dat", "mod-field"}});
    auto base = host::make_zip_mount(root / "base.pk4");
    auto mod = host::make_zip_mount(root / "mod.zip");
    CHECK((base.has_value() && mod.has_value()));
    if (!base || !mod) return;

    io::vfs table;
    table.add(*base);
    table.add(*mod);
    CHECK(read_all(table, "Bin/Field.DAT;1") == "mod-field");
    CHECK(table.stat("bin/world.dat")->size == 5000);
    std::array<std::byte, 8> out{};
    CHECK((table.read_range("bin/world.dat", 4996, out) == 4u && out[0] == std::byte{'w'}));
    const auto listed = table.list("bin");
    const std::vector<io::dir_entry> wanted{{"field.dat", false}, {"world.dat", false}};
    CHECK((listed && *listed == wanted));
}

void test_rejected_archives(const fs::path& root) {
    put(root / "noise.zip", "this is not a zip archive at all");
    CHECK(host::make_zip_mount(root / "noise.zip") == std::unexpected(vfs_error::corrupt));
    make_zip(root / "whole.zip", {{"a", "aaaa"}, {"b", "bbbb"}});
    const auto whole = disk(root / "whole.zip");
    put(root / "cut.zip", std::string_view(whole).substr(0, whole.size() - 10));
    CHECK(host::make_zip_mount(root / "cut.zip") == std::unexpected(vfs_error::corrupt));
    CHECK(host::make_zip_mount(root / "missing.zip") == std::unexpected(vfs_error::not_found));
#if !defined(_WIN32)
    fs::permissions(root / "whole.zip", fs::perms::none);
    if (::geteuid() != 0) CHECK(host::make_zip_mount(root / "whole.zip") == std::unexpected(vfs_error::denied));
    fs::permissions(root / "whole.zip", fs::perms::owner_read);
#endif

    make_zip(root / "escape.zip", {{"../evil", "x"}});
    CHECK(host::make_zip_mount(root / "escape.zip") == std::unexpected(vfs_error::invalid_path));
    make_zip(root / "twice.zip", {{"a.txt", "1"}, {"A.TXT", "2"}});
    CHECK(host::make_zip_mount(root / "twice.zip") == std::unexpected(vfs_error::ambiguous));

    make_zip(root / "big.zip", {{"big", std::string(100, 'x'), true}});
    CHECK(host::make_zip_mount(root / "big.zip", {.max_file_size = 99}) == std::unexpected(vfs_error::too_large));
    CHECK(host::make_zip_mount(root / "big.zip", {.max_total_size = 99}) == std::unexpected(vfs_error::too_large));
    make_zip(root / "bomb.zip", {{"zeros", std::string(1 << 20, '\0')}});
    CHECK(host::make_zip_mount(root / "bomb.zip", {.max_ratio = 100}) == std::unexpected(vfs_error::too_large));
    CHECK(host::make_zip_mount(root / "bomb.zip", {.max_ratio = 2000}).has_value());
    // 21 bytes packed below 21 but above 10.5: a ratio between 1 and 2 fails at 1 and passes at 2.
    make_zip(root / "dense.zip", {{"d", "123456789012345678901"}});
    const auto packed = packed_size(root / "dense.zip");
    CHECK((packed < 21 && packed * 2 > 21));
    CHECK(host::make_zip_mount(root / "dense.zip", {.max_ratio = 1}) == std::unexpected(vfs_error::too_large));
    CHECK(host::make_zip_mount(root / "dense.zip", {.max_ratio = 2}).has_value());
    CHECK(host::make_zip_mount(root / "big.zip", {.max_ratio = 1}).has_value()); // stored: exactly 1

    make_zip(root / "locked.zip", {{"secret", std::string(64, 'h')}}); // deflated, so sizes may differ
    mark_encrypted(root / "locked.zip");
    CHECK(host::make_zip_mount(root / "locked.zip") == std::unexpected(vfs_error::denied));
}

void test_damaged_entry(const fs::path& root) {
    make_zip(root / "crc.zip", {{"data", "PAYLOAD-PAYLOAD", true}});
    auto bytes = disk(root / "crc.zip");
    bytes[bytes.find("PAYLOAD-PAYLOAD")] = 'X';
    put(root / "crc.zip", bytes);
    auto mount = host::make_zip_mount(root / "crc.zip");
    CHECK(mount.has_value());
    if (mount) CHECK((*mount)->open("data") == std::unexpected(vfs_error::corrupt));
}

void test_independent_mounts(const fs::path& root) {
    const auto path = root / "hot.pk4";
    std::string first(100000, '\0');
    // Keep the compressed stream long enough to cross several input blocks.
    std::uint32_t state = 0x1234abcd;
    for (auto& ch : first) {
        state = state * 1664525u + 1013904223u;
        ch = static_cast<char>(state >> 24);
    }
    const std::string second(100000, 'b');
    make_zip(path, {{"entry", first}});
    REQUIRE(packed_size(path) > 32768);
    io::vfs old_world;
    io::vfs new_world;
    auto old_archive = host::make_zip_mount(path);
    auto duplicate = host::make_zip_mount(path);
    REQUIRE(old_archive);
    REQUIRE(duplicate);
    const auto original = old_world.add(std::move(*old_archive));
    const auto other = new_world.add(std::move(*duplicate));
    CHECK(read_all(new_world, "entry") == first);
    REQUIRE(new_world.remove(other));
    CHECK(read_all(old_world, "entry") == first);

    make_zip(root / "update", {{"entry", second}});
    host::replace_file(path, disk(root / "update"));
    auto updated = host::make_zip_mount(path);
    REQUIRE(updated);
    new_world.add(std::move(*updated));
    std::latch ready{4};
    std::array<bool, 4> matched{};
    {
        std::vector<std::jthread> workers;
        workers.reserve(matched.size());
        for (auto& result : matched) {
            workers.emplace_back([&] {
                ready.arrive_and_wait();
                result = read_all(old_world, "entry") == first && read_all(new_world, "entry") == second;
            });
        }
    }
    for (bool result : matched) CHECK(result);
    REQUIRE(old_world.remove(original));
    CHECK(read_all(new_world, "entry") == second);
}

void test_link_entries(const fs::path& root) {
    const auto path = root / "links.pk4";
    make_zip(path, {{"link", "msg"}, {"msg", "text"}});
    auto bytes = disk(path);
    const auto first = bytes.find("PK\1\2");
    REQUIRE(first != std::string::npos);
    const auto second = bytes.find("PK\1\2", first + 1);
    REQUIRE(second != std::string::npos);
    bytes[first + 5] = 3;
    bytes[second + 5] = 3;
    base::store_le(bytes.data() + first + 40, std::uint16_t{0120777});
    base::store_le(bytes.data() + second + 40, std::uint16_t{0600});
    put(path, bytes);
    auto mounted = host::make_zip_mount(path);
    REQUIRE(mounted);
    io::vfs files;
    files.add(std::move(*mounted));
    CHECK(files.stat("link") == std::unexpected(vfs_error::not_found));
    CHECK(read_all(files, "msg") == "text");
}

void test_streaming_and_zip64(const fs::path& root) {
    make_zip(root / "plain", {{"msg", "text", true}});
    const auto plain = disk(root / "plain");
    const auto directory = plain.find("PK\1\2");
    REQUIRE(directory != std::string::npos);
    const auto read = [](const std::string& bytes) {
        auto source = std::make_shared<io::memory_source>(std::as_bytes(std::span(bytes)));
        auto mount = archive::make_zip_mount(source);
        REQUIRE(mount);
        io::vfs files;
        files.add(std::move(*mount));
        CHECK(read_all(files, "msg") == "text");
    };

    // A non-seeking writer records CRC and sizes after the content.
    auto streamed = plain;
    streamed[6] |= 8;
    streamed[directory + 8] |= 8;
    streamed.insert(directory, "PK\7\10" + plain.substr(14, 12));
    streamed.replace(14, 12, 12, '\0');
    base::store_le(streamed.data() + streamed.size() - 6, static_cast<std::uint32_t>(directory + 16));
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
    base::store_le(local.data() + extra + 4, std::uint64_t{4});
    base::store_le(local.data() + extra + 12, std::uint64_t{4});
    base::store_le(local.data() + local.size() - 6, static_cast<std::uint32_t>(directory + 20));
    read(local);

    // Encode all offsets, counts and sizes in the optional 64-bit records.
    auto wide = plain.substr(0, plain.size() - 22);
    const auto append = [&](std::uint64_t value) {
        wide.append(8, '\0');
        base::store_le(wide.data() + wide.size() - 8, value);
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
} // namespace

TEST_CASE("foundation_host_zip_mount") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
    test_reads_and_overlay(root);
    test_rejected_archives(root);
    test_damaged_entry(root);
    test_independent_mounts(root);
    test_link_entries(root);
    test_streaming_and_zip64(root);
}
