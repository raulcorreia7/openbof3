#include <bof3/legacy/virtual_emi.hpp>
#include <content/retail/emi.hpp>
#include <foundation/io/vfs.hpp>

#include <cstddef>
#include <cstdint>
#include <doctest/doctest.h>
#include <expected>
#include <functional>
#include <initializer_list>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace bof3::legacy;
using content::retail::EmiArchive;
using content::retail::EmiEntry;
using foundation::io::byte_source;
using foundation::io::dir_entry;
using foundation::io::entry_info;
using foundation::io::make_memory_mount;
using foundation::io::mount;
using foundation::io::named_bytes;
using foundation::io::vfs;
using foundation::io::vfs_error;

std::vector<std::byte> to_bytes(std::string_view text) {
    std::vector<std::byte> out(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) out[i] = static_cast<std::byte>(text[i]);
    return out;
}

std::uint32_t first_word(std::span<const std::byte> payload) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < payload.size() && i < 4; ++i) {
        value |= std::to_integer<std::uint32_t>(payload[i]) << (i * 8);
    }
    return value;
}

EmiArchive make_archive() {
    EmiArchive archive;
    archive.version = 0x76543210;
    archive.magic = {std::byte{'M'}, std::byte{'A'}, std::byte{'T'}, std::byte{'H'},
                     std::byte{'_'}, std::byte{'T'}, std::byte{'B'}, std::byte{'L'}};
    archive.header_padding.assign(content::retail::emi_sector_size - content::retail::emi_header_size -
                                      3 * content::retail::emi_toc_entry_size,
                                  std::byte{0xd7});
    archive.trailing_padding.assign(content::retail::emi_sector_size, std::byte{0xa5});

    EmiEntry table;
    table.ram_ptr = 0x80100100;
    table.first_word = 0x11111111;
    table.file_type = 2;
    table.table_unknown = 0xa100;
    table.payload = to_bytes("table");
    table.padding.assign(content::retail::emi_sector_size - table.payload.size(), std::byte{0x31});

    EmiEntry code;
    code.ram_ptr = 0x80100200;
    code.first_word = 0xdeadbeef;
    code.file_type = 1;
    code.table_unknown = 0xa101;
    code.payload = {std::byte{0x27}, std::byte{0xbd}, std::byte{0xff}, std::byte{0xe8},
                    std::byte{0xaf}, std::byte{0xbf}, std::byte{0x00}, std::byte{0x1c}};
    code.padding.assign(content::retail::emi_sector_size - code.payload.size(), std::byte{0x32});

    EmiEntry data;
    data.ram_ptr = 0x80100300;
    data.first_word = 0xcafebabe;
    data.file_type = 0;
    data.table_unknown = 0xa102;
    data.payload = to_bytes("data");
    data.padding.assign(content::retail::emi_sector_size - data.payload.size(), std::byte{0x33});

    archive.entries = {std::move(table), std::move(code), std::move(data)};
    return content::retail::parse_emi(content::retail::encode_emi(archive));
}

std::shared_ptr<const mount> memory_mount(std::vector<named_bytes> files) {
    auto made = make_memory_mount(std::move(files));
    if (!made) throw std::logic_error("test memory mount rejected");
    return *made;
}

vfs make_vfs(std::initializer_list<named_bytes> files) {
    vfs table;
    table.add(memory_mount(std::vector<named_bytes>(files)));
    return table;
}

EmiSlotClassifier classify_by_type() {
    return [](std::size_t, const EmiEntry& entry) {
        if (entry.file_type == 1) return EmiSlotKind::OpaqueCode;
        if (entry.file_type == 2) return EmiSlotKind::Table;
        return EmiSlotKind::Data;
    };
}

void check_entry_equal(const EmiEntry& actual, const EmiEntry& expected) {
    CHECK(actual.offset == expected.offset);
    CHECK(actual.size == expected.size);
    CHECK(actual.ram_ptr == expected.ram_ptr);
    CHECK(actual.first_word == expected.first_word);
    CHECK(actual.file_type == expected.file_type);
    CHECK(actual.table_unknown == expected.table_unknown);
    CHECK(actual.payload == expected.payload);
    CHECK(actual.padding == expected.padding);
}

void check_entry_content_equal(const EmiEntry& actual, const EmiEntry& expected) {
    CHECK(actual.size == expected.size);
    CHECK(actual.ram_ptr == expected.ram_ptr);
    CHECK(actual.first_word == expected.first_word);
    CHECK(actual.file_type == expected.file_type);
    CHECK(actual.table_unknown == expected.table_unknown);
    CHECK(actual.payload == expected.payload);
    CHECK(actual.padding == expected.padding);
}

void check_archive_equal(const EmiArchive& actual, const EmiArchive& expected) {
    CHECK(actual.version == expected.version);
    CHECK(actual.magic == expected.magic);
    CHECK(actual.header_padding == expected.header_padding);
    CHECK(actual.trailing_padding == expected.trailing_padding);
    REQUIRE(actual.entries.size() == expected.entries.size());
    for (std::size_t i = 0; i < expected.entries.size(); ++i) {
        CAPTURE(i);
        check_entry_equal(actual.entries[i], expected.entries[i]);
    }
}

void check_error(const std::expected<EmiArchive, VirtualEmiError>& result, VirtualEmiErrorCode code) {
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == code);
    CHECK_FALSE(result.error().message.empty());
}

class broken_mount final : public mount {
public:
    std::expected<entry_info, vfs_error> stat(std::string_view) const override {
        return std::unexpected(vfs_error::corrupt);
    }
    std::expected<std::unique_ptr<byte_source>, vfs_error> open(std::string_view) const override {
        return std::unexpected(vfs_error::corrupt);
    }
    std::expected<std::vector<dir_entry>, vfs_error> list(std::string_view) const override {
        return std::unexpected(vfs_error::corrupt);
    }
};

class declared_size_source final : public byte_source {
public:
    explicit declared_size_source(std::uint64_t size) : size_(size) {}
    std::uint64_t size() const noexcept override { return size_; }
    std::expected<std::size_t, foundation::io::read_error> read_at(std::uint64_t, std::span<std::byte>) const override {
        return std::unexpected(foundation::io::read_error::source_failed);
    }

private:
    std::uint64_t size_;
};

class declared_size_mount final : public mount {
public:
    explicit declared_size_mount(std::uint64_t size) : size_(size) {}
    std::expected<entry_info, vfs_error> stat(std::string_view path) const override {
        if (path == "emi/bin/area001.emi") return entry_info{0, true};
        if (path == "emi/bin/area001.emi/0.bin") return entry_info{size_, false};
        return std::unexpected(vfs_error::not_found);
    }
    std::expected<std::unique_ptr<byte_source>, vfs_error> open(std::string_view path) const override {
        if (path != "emi/bin/area001.emi/0.bin") return std::unexpected(vfs_error::not_found);
        ++open_calls;
        return std::unexpected(vfs_error::io);
    }
    std::expected<std::vector<dir_entry>, vfs_error> list(std::string_view directory) const override {
        if (directory == "emi/bin/area001.emi") {
            return std::vector<dir_entry>{{"0.bin", false}};
        }
        return std::unexpected(vfs_error::not_found);
    }

    mutable std::size_t open_calls = 0;

private:
    std::uint64_t size_;
};

class tracked_size_source final : public byte_source {
public:
    tracked_size_source(std::uint64_t size, std::shared_ptr<std::size_t> reads)
        : size_(size), reads_(std::move(reads)) {}
    std::uint64_t size() const noexcept override { return size_; }
    std::expected<std::size_t, foundation::io::read_error> read_at(std::uint64_t, std::span<std::byte>) const override {
        ++*reads_;
        return std::unexpected(foundation::io::read_error::source_failed);
    }

private:
    std::uint64_t size_;
    std::shared_ptr<std::size_t> reads_;
};

class mismatched_size_mount final : public mount {
public:
    mismatched_size_mount(std::uint64_t declared_size, std::uint64_t source_size)
        : declared_size_(declared_size), source_size_(source_size), reads_(std::make_shared<std::size_t>(0)) {}
    std::expected<entry_info, vfs_error> stat(std::string_view path) const override {
        if (path == "emi/bin/area001.emi") return entry_info{0, true};
        if (path == "emi/bin/area001.emi/0.bin") return entry_info{declared_size_, false};
        return std::unexpected(vfs_error::not_found);
    }
    std::expected<std::unique_ptr<byte_source>, vfs_error> open(std::string_view path) const override {
        if (path != "emi/bin/area001.emi/0.bin") return std::unexpected(vfs_error::not_found);
        return std::make_unique<tracked_size_source>(source_size_, reads_);
    }
    std::expected<std::vector<dir_entry>, vfs_error> list(std::string_view directory) const override {
        if (directory == "emi/bin/area001.emi") {
            return std::vector<dir_entry>{{"0.bin", false}};
        }
        return std::unexpected(vfs_error::not_found);
    }

    std::size_t reads() const { return *reads_; }

private:
    std::uint64_t declared_size_;
    std::uint64_t source_size_;
    std::shared_ptr<std::size_t> reads_;
};

constexpr std::string_view kArchivePath = "bin/area001.emi";

TEST_CASE("virtual_emi: missing overlay directory leaves archive unchanged") {
    const auto original = make_archive();
    auto archive = make_archive();
    const vfs files;
    const auto result = resolve_virtual_emi(archive, files, kArchivePath, classify_by_type());
    REQUIRE(result.has_value());
    check_archive_equal(*result, original);
    check_archive_equal(archive, original);
}

TEST_CASE("virtual_emi: sparse same-size overlay updates only the targeted slot") {
    const auto original = make_archive();
    auto archive = make_archive();
    const auto original_bytes = content::retail::encode_emi(original);

    const auto files = make_vfs({{"EMI/BIN/AREA001.EMI/0.BIN", to_bytes("new!!")}});
    const auto result = resolve_virtual_emi(archive, files, "BIN\\Area001.emi", classify_by_type());
    REQUIRE(result.has_value());

    const auto expected_payload = to_bytes("new!!");
    const auto& table_entry = result->entries[0];
    CHECK(table_entry.payload == expected_payload);
    CHECK(table_entry.size == expected_payload.size());
    CHECK(table_entry.first_word == first_word(expected_payload));
    CHECK(table_entry.ram_ptr == original.entries[0].ram_ptr);
    CHECK(table_entry.file_type == original.entries[0].file_type);
    CHECK(table_entry.table_unknown == original.entries[0].table_unknown);
    CHECK(table_entry.padding == original.entries[0].padding);
    check_entry_equal(result->entries[1], original.entries[1]);
    check_entry_equal(result->entries[2], original.entries[2]);
    CHECK(result->header_padding == original.header_padding);
    CHECK(result->trailing_padding == original.trailing_padding);
    CHECK(result->version == original.version);
    CHECK(result->magic == original.magic);

    const auto result_bytes = content::retail::encode_emi(*result);
    const auto payload_at = static_cast<std::size_t>(original.entries[0].offset);
    for (std::size_t i = 0; i < original_bytes.size(); ++i) {
        const bool is_target_payload = i >= payload_at && i < payload_at + expected_payload.size();
        const bool is_target_first_word =
            i >= content::retail::emi_header_size + 8 && i < content::retail::emi_header_size + 12;
        if (!is_target_payload && !is_target_first_word) {
            REQUIRE(result_bytes[i] == original_bytes[i]);
        }
    }

    check_archive_equal(archive, original);
    check_entry_equal(result->entries[1], original.entries[1]);
}

TEST_CASE("virtual_emi: resized overlay leaves original code and unknown fields untouched") {
    const auto original = make_archive();
    auto archive = make_archive();
    std::vector<std::byte> wide(content::retail::emi_sector_size + 2, std::byte{0x44});
    const auto files =
        make_vfs({{"emi/bin/area001.emi/0.bin", wide}, {"emi/bin/area001.emi/2.bin", to_bytes("resized-data")}});
    const auto result = resolve_virtual_emi(archive, files, kArchivePath, classify_by_type());
    REQUIRE(result.has_value());

    CHECK(result->entries[0].payload == wide);
    CHECK(result->entries[0].size == wide.size());
    CHECK(result->entries[0].first_word == 0x44444444);
    CHECK(result->entries[0].ram_ptr == original.entries[0].ram_ptr);
    CHECK(result->entries[0].file_type == original.entries[0].file_type);
    CHECK(result->entries[0].table_unknown == original.entries[0].table_unknown);
    CHECK(result->entries[0].padding == original.entries[0].padding);

    check_entry_content_equal(result->entries[1], original.entries[1]);
    CHECK(result->entries[2].payload == to_bytes("resized-data"));
    CHECK(result->entries[2].size == to_bytes("resized-data").size());
    CHECK(result->entries[2].first_word == first_word(to_bytes("resized-data")));
    CHECK(result->entries[2].ram_ptr == original.entries[2].ram_ptr);
    CHECK(result->entries[2].file_type == original.entries[2].file_type);
    CHECK(result->entries[2].table_unknown == original.entries[2].table_unknown);
    CHECK(result->entries[2].padding == original.entries[2].padding);
    CHECK(result->header_padding == original.header_padding);
    CHECK(result->trailing_padding == original.trailing_padding);

    const auto reparsed = content::retail::parse_emi(content::retail::encode_emi(*result));
    CHECK(reparsed.entries[0].payload == wide);
    CHECK(reparsed.entries[1].offset == 3 * content::retail::emi_sector_size);
    CHECK(reparsed.entries[1].payload == original.entries[1].payload);
    CHECK(reparsed.entries[1].first_word == original.entries[1].first_word);
    CHECK(reparsed.entries[1].file_type == original.entries[1].file_type);
    CHECK(reparsed.entries[1].table_unknown == original.entries[1].table_unknown);
    CHECK(reparsed.entries[2].payload == to_bytes("resized-data"));
    check_archive_equal(archive, original);
}

TEST_CASE("virtual_emi: overlay for opaque code slot is refused atomically") {
    const auto original = make_archive();
    auto archive = make_archive();
    const auto files =
        make_vfs({{"emi/bin/area001.emi/0.bin", to_bytes("valid")}, {"emi/bin/area001.emi/1.bin", to_bytes("code!")}});
    const auto result = resolve_virtual_emi(archive, files, kArchivePath, classify_by_type());
    check_error(result, VirtualEmiErrorCode::not_replaceable);
    CHECK(content::retail::encode_emi(archive) == content::retail::encode_emi(original));
    check_archive_equal(archive, original);
}

TEST_CASE("virtual_emi: invalid overlays, paths and callbacks fail atomically") {
    const auto original = make_archive();
    auto archive = make_archive();
    const auto expect_error = [&](const vfs& files, std::string_view path, VirtualEmiErrorCode code,
                                  const EmiSlotClassifier& classify) {
        const auto result = resolve_virtual_emi(archive, files, path, classify);
        check_error(result, code);
        check_archive_equal(archive, original);
    };

    expect_error(make_vfs({{"emi/bin/area001.emi/0.txt", to_bytes("x")}}), kArchivePath,
                 VirtualEmiErrorCode::invalid_overlay, classify_by_type());
    expect_error(make_vfs({{"emi/bin/area001.emi/slot.bin", to_bytes("x")}}), kArchivePath,
                 VirtualEmiErrorCode::invalid_overlay, classify_by_type());
    expect_error(make_vfs({{"emi/bin/area001.emi/sub/0.bin", to_bytes("x")}}), kArchivePath,
                 VirtualEmiErrorCode::invalid_overlay, classify_by_type());
    expect_error(make_vfs({{"emi/bin/area001.emi/3.bin", to_bytes("x")}}), kArchivePath,
                 VirtualEmiErrorCode::invalid_overlay, classify_by_type());
    expect_error(vfs{}, "../area.emi", VirtualEmiErrorCode::invalid_path, classify_by_type());
    expect_error(make_vfs({{"emi/bin/area001.emi/0.bin", to_bytes("x")}}), kArchivePath,
                 VirtualEmiErrorCode::invalid_argument, EmiSlotClassifier{});
    const EmiSlotClassifier unknown_kind = [](std::size_t, const EmiEntry&) { return static_cast<EmiSlotKind>(0x7f); };
    expect_error(make_vfs({{"emi/bin/area001.emi/0.bin", to_bytes("x")}}), kArchivePath,
                 VirtualEmiErrorCode::invalid_argument, unknown_kind);

    vfs broken;
    broken.add(std::make_shared<broken_mount>());
    expect_error(broken, kArchivePath, VirtualEmiErrorCode::io_failed, classify_by_type());
}

TEST_CASE("virtual_emi: duplicate slot names and VFS conflicts are ambiguous") {
    const auto original = make_archive();
    auto archive = make_archive();
    const auto duplicate =
        make_vfs({{"emi/bin/area001.emi/0.bin", to_bytes("a")}, {"emi/bin/area001.emi/00.bin", to_bytes("b")}});
    check_error(resolve_virtual_emi(archive, duplicate, kArchivePath, classify_by_type()),
                VirtualEmiErrorCode::ambiguous_overlay);
    check_archive_equal(archive, original);

    vfs conflict;
    conflict.add(memory_mount({{"emi/bin/area001.emi/0.bin", to_bytes("a")}}), 1);
    conflict.add(memory_mount({{"emi/bin/area001.emi/0.bin", to_bytes("b")}}), 1);
    check_error(resolve_virtual_emi(archive, conflict, kArchivePath, classify_by_type()),
                VirtualEmiErrorCode::ambiguous_overlay);
    check_archive_equal(archive, original);
}

TEST_CASE("virtual_emi: default overlay budgets reject huge declared sizes before opening") {
    const auto original = make_archive();
    auto archive = make_archive();

    auto huge_total_mount = std::make_shared<declared_size_mount>(std::uint64_t{512} * 1024 * 1024);
    vfs huge_total;
    huge_total.add(huge_total_mount);
    check_error(resolve_virtual_emi(archive, huge_total, kArchivePath, classify_by_type()),
                VirtualEmiErrorCode::oversize_overlay);
    CHECK(huge_total_mount->open_calls == 0);
    check_archive_equal(archive, original);

    auto beyond_u32_mount = std::make_shared<declared_size_mount>(std::uint64_t{1} << 32);
    vfs beyond_u32;
    beyond_u32.add(beyond_u32_mount);
    check_error(resolve_virtual_emi(archive, beyond_u32, kArchivePath, classify_by_type()),
                VirtualEmiErrorCode::oversize_overlay);
    CHECK(beyond_u32_mount->open_calls == 0);
    check_archive_equal(archive, original);

    auto per_slot_mount = std::make_shared<declared_size_mount>(2048);
    vfs per_slot_files;
    per_slot_files.add(per_slot_mount);
    VirtualEmiOptions per_slot;
    per_slot.max_overlay_bytes = 1024;
    check_error(resolve_virtual_emi(archive, per_slot_files, kArchivePath, classify_by_type(), per_slot),
                VirtualEmiErrorCode::oversize_overlay);
    CHECK(per_slot_mount->open_calls == 0);
    check_archive_equal(archive, original);
}

TEST_CASE("virtual_emi: overlay source must match stat before reading") {
    const auto original = make_archive();

    const std::pair<std::uint64_t, std::uint64_t> mismatches[] = {{4, 8}, {8, 4}};
    for (const auto& [declared, actual] : mismatches) {
        auto archive = make_archive();
        auto provider = std::make_shared<mismatched_size_mount>(declared, actual);
        vfs files;
        files.add(provider);
        check_error(resolve_virtual_emi(archive, files, kArchivePath, classify_by_type()),
                    VirtualEmiErrorCode::io_failed);
        CHECK(provider->reads() == 0);
        check_archive_equal(archive, original);
    }
}

TEST_CASE("virtual_emi: fixed layout keeps original payload lengths") {
    const auto original = make_archive();
    VirtualEmiOptions fixed;
    fixed.layout = EmiLayout::Fixed;

    auto archive = make_archive();
    const auto same_size = make_vfs({{"emi/bin/area001.emi/0.bin", to_bytes("new!!")}});
    const auto accepted = resolve_virtual_emi(archive, same_size, kArchivePath, classify_by_type(), fixed);
    REQUIRE(accepted.has_value());
    CHECK(accepted->entries[0].payload == to_bytes("new!!"));
    check_archive_equal(archive, original);

    auto resized_archive = make_archive();
    const auto resized = make_vfs({{"emi/bin/area001.emi/2.bin", to_bytes("resized-data")}});
    check_error(resolve_virtual_emi(resized_archive, resized, kArchivePath, classify_by_type(), fixed),
                VirtualEmiErrorCode::invalid_overlay);
    check_archive_equal(resized_archive, original);
}

TEST_CASE("virtual_emi: per-slot and total overlay budgets fail atomically") {
    const auto original = make_archive();
    auto archive = make_archive();
    const auto files =
        make_vfs({{"emi/bin/area001.emi/0.bin", to_bytes("abc")}, {"emi/bin/area001.emi/2.bin", to_bytes("de")}});

    VirtualEmiOptions per_slot;
    per_slot.max_overlay_bytes = 2;
    check_error(resolve_virtual_emi(archive, files, kArchivePath, classify_by_type(), per_slot),
                VirtualEmiErrorCode::oversize_overlay);
    check_archive_equal(archive, original);

    VirtualEmiOptions total;
    total.max_total_overlay_bytes = 4;
    check_error(resolve_virtual_emi(archive, files, kArchivePath, classify_by_type(), total),
                VirtualEmiErrorCode::oversize_overlay);
    check_archive_equal(archive, original);

    VirtualEmiOptions exact;
    exact.max_total_overlay_bytes = 5;
    const auto result = resolve_virtual_emi(archive, files, kArchivePath, classify_by_type(), exact);
    REQUIRE(result.has_value());
    CHECK(result->entries[0].payload == to_bytes("abc"));
    CHECK(result->entries[2].payload == to_bytes("de"));
    check_entry_equal(result->entries[1], original.entries[1]);
    check_archive_equal(archive, original);
}

} // namespace
