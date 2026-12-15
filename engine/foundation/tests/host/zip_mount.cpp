#include <foundation/host/zip_mount.hpp>

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>
#include <zlib.h>

namespace {
namespace fs = std::filesystem;
using namespace foundation;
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
        const std::uint32_t local_off = static_cast<std::uint32_t>(out.size());
        const std::uint32_t crc = static_cast<std::uint32_t>(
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
        const std::uint32_t comp_sz = static_cast<std::uint32_t>(payload.size());
        const std::uint32_t uncomp_sz = static_cast<std::uint32_t>(f.data.size());
        const std::uint16_t name_len = static_cast<std::uint16_t>(f.name.size());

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
    const std::uint32_t cd_off = static_cast<std::uint32_t>(out.size());
    const std::uint32_t cd_sz = static_cast<std::uint32_t>(cd.size());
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

void put(const fs::path& path, std::string_view bytes) { std::ofstream(path, std::ios::binary) << bytes; }

std::uint64_t packed_size(const fs::path& path) {
    const auto bytes = disk(path);
    std::uint32_t comp = 0;
    if (bytes.size() >= 22u) std::memcpy(&comp, bytes.data() + 18u, sizeof(comp));
    return comp;
}

// Sets the "encrypted" flag on every header, as a PKWARE-encrypted entry carries it.
void mark_encrypted(const fs::path& path) {
    auto bytes = disk(path);
    for (const auto& [signature, flags] : {std::pair{std::string_view("PK\3\4", 4), 6}, {std::string_view("PK\1\2", 4), 8}})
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
    make_zip(root / "base.pk4", {{"BIN/FIELD.DAT", "base-field"}, {"bin/world.dat", std::string(5000, 'w')}, {"docs/", ""}});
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
    fs::permissions(root / "whole.zip", fs::perms::none);
    if (::geteuid() != 0) CHECK(host::make_zip_mount(root / "whole.zip") == std::unexpected(vfs_error::denied));
    fs::permissions(root / "whole.zip", fs::perms::owner_read);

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
}

TEST_CASE("foundation_host_zip_mount") {

    const auto root = fs::temp_directory_path() / ("zip-mount-" + std::to_string(::getpid()));
    fs::remove_all(root);
    fs::create_directories(root);
    test_reads_and_overlay(root);
    test_rejected_archives(root);
    test_damaged_entry(root);
    fs::remove_all(root);
}
