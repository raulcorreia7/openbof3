#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/import/virtual_emi.hpp>
#include <bof3/assets/schema/types.hpp>
#include <engine/core/vfs/vfs.hpp>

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

using namespace bof3::assets::import;
using bof3::assets::formats::EmiArchive;
using bof3::assets::formats::EmiEntry;
using io::ByteSource;
using io::DirEntry;
using io::EntryInfo;
using io::MakeMemoryMount;
using io::Mount;
using io::NamedBytes;
using io::Vfs;
using io::VfsError;

std::vector<std::byte> ToBytes(std::string_view text) {
    std::vector<std::byte> out(text.size());
    for (usize i = 0; i < text.size(); ++i) out[i] = static_cast<std::byte>(text[i]);
    return out;
}

u32 FirstWord(std::span<const std::byte> payload) {
    u32 value = 0;
    for (usize i = 0; i < payload.size() && i < 4; ++i) {
        value |= std::to_integer<u32>(payload[i]) << (i * 8);
    }
    return value;
}

EmiArchive MakeArchive() {
    EmiArchive archive;
    archive.version = 0x76543210;
    archive.magic = {std::byte{'M'}, std::byte{'A'}, std::byte{'T'}, std::byte{'H'},
                     std::byte{'_'}, std::byte{'T'}, std::byte{'B'}, std::byte{'L'}};
    archive.header_padding.assign(bof3::assets::formats::kEmiSectorSize - bof3::assets::formats::kEmiHeaderSize -
                                      3 * bof3::assets::formats::kEmiTocEntrySize,
                                  std::byte{0xd7});
    archive.trailing_padding.assign(bof3::assets::formats::kEmiSectorSize, std::byte{0xa5});

    EmiEntry table;
    table.ram_ptr = 0x80100100;
    table.first_word = 0x11111111;
    table.file_type = 2;
    table.table_unknown = 0xa100;
    table.payload = ToBytes("table");
    table.padding.assign(bof3::assets::formats::kEmiSectorSize - table.payload.size(), std::byte{0x31});

    EmiEntry code;
    code.ram_ptr = 0x80100200;
    code.first_word = 0xdeadbeef;
    code.file_type = 1;
    code.table_unknown = 0xa101;
    code.payload = {std::byte{0x27}, std::byte{0xbd}, std::byte{0xff}, std::byte{0xe8},
                    std::byte{0xaf}, std::byte{0xbf}, std::byte{0x00}, std::byte{0x1c}};
    code.padding.assign(bof3::assets::formats::kEmiSectorSize - code.payload.size(), std::byte{0x32});

    EmiEntry data;
    data.ram_ptr = 0x80100300;
    data.first_word = 0xcafebabe;
    data.file_type = 0;
    data.table_unknown = 0xa102;
    data.payload = ToBytes("data");
    data.padding.assign(bof3::assets::formats::kEmiSectorSize - data.payload.size(), std::byte{0x33});

    archive.entries = {std::move(table), std::move(code), std::move(data)};
    return bof3::assets::formats::ParseEmi(bof3::assets::formats::EncodeEmi(archive));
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

void CheckEntryEqual(const EmiEntry& actual, const EmiEntry& expected) {
    CHECK(actual.offset == expected.offset);
    CHECK(actual.size == expected.size);
    CHECK(actual.ram_ptr == expected.ram_ptr);
    CHECK(actual.first_word == expected.first_word);
    CHECK(actual.file_type == expected.file_type);
    CHECK(actual.table_unknown == expected.table_unknown);
    CHECK(actual.payload == expected.payload);
    CHECK(actual.padding == expected.padding);
}

void CheckEntryContentEqual(const EmiEntry& actual, const EmiEntry& expected) {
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
    for (usize i = 0; i < expected.entries.size(); ++i) {
        CAPTURE(i);
        CheckEntryEqual(actual.entries[i], expected.entries[i]);
    }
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

class DeclaredSizeSource final : public ByteSource {
public:
    explicit DeclaredSizeSource(u64 size) : m_size(size) {}
    u64 size() const noexcept override { return m_size; }
    std::expected<usize, io::ReadError> ReadAt(u64, std::span<std::byte>) const override {
        return std::unexpected(io::ReadError::SourceFailed);
    }

private:
    u64 m_size;
};

class DeclaredSizeMount final : public Mount {
public:
    explicit DeclaredSizeMount(u64 size) : m_size(size) {}
    std::expected<EntryInfo, VfsError> Stat(std::string_view path) const override {
        if (path == "emi/bin/area001.emi") return EntryInfo{0, true};
        if (path == "emi/bin/area001.emi/0.bin") return EntryInfo{m_size, false};
        return std::unexpected(VfsError::NotFound);
    }
    std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view path) const override {
        if (path != "emi/bin/area001.emi/0.bin") return std::unexpected(VfsError::NotFound);
        ++open_calls;
        return std::unexpected(VfsError::Io);
    }
    std::expected<std::vector<DirEntry>, VfsError> List(std::string_view directory) const override {
        if (directory == "emi/bin/area001.emi") {
            return std::vector<DirEntry>{{"0.bin", false}};
        }
        return std::unexpected(VfsError::NotFound);
    }

    mutable usize open_calls = 0;

private:
    u64 m_size;
};

class TrackedSizeSource final : public ByteSource {
public:
    TrackedSizeSource(u64 size, std::shared_ptr<usize> reads) : m_size(size), m_reads(std::move(reads)) {}
    u64 size() const noexcept override { return m_size; }
    std::expected<usize, io::ReadError> ReadAt(u64, std::span<std::byte>) const override {
        ++*m_reads;
        return std::unexpected(io::ReadError::SourceFailed);
    }

private:
    u64 m_size;
    std::shared_ptr<usize> m_reads;
};

class MismatchedSizeMount final : public Mount {
public:
    MismatchedSizeMount(u64 declared_size, u64 source_size)
        : m_declared_size(declared_size), m_source_size(source_size), m_reads(std::make_shared<usize>(0)) {}
    std::expected<EntryInfo, VfsError> Stat(std::string_view path) const override {
        if (path == "emi/bin/area001.emi") return EntryInfo{0, true};
        if (path == "emi/bin/area001.emi/0.bin") return EntryInfo{m_declared_size, false};
        return std::unexpected(VfsError::NotFound);
    }
    std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view path) const override {
        if (path != "emi/bin/area001.emi/0.bin") return std::unexpected(VfsError::NotFound);
        return std::make_unique<TrackedSizeSource>(m_source_size, m_reads);
    }
    std::expected<std::vector<DirEntry>, VfsError> List(std::string_view directory) const override {
        if (directory == "emi/bin/area001.emi") {
            return std::vector<DirEntry>{{"0.bin", false}};
        }
        return std::unexpected(VfsError::NotFound);
    }

    usize Reads() const { return *m_reads; }

private:
    u64 m_declared_size;
    u64 m_source_size;
    std::shared_ptr<usize> m_reads;
};

constexpr std::string_view kArchivePath = "bin/area001.emi";

TEST_CASE("virtual_emi: missing overlay directory leaves archive unchanged") {
    const auto original = MakeArchive();
    auto archive = MakeArchive();
    const Vfs files;
    const auto result = ResolveVirtualEmi(archive, files, kArchivePath, ClassifyByType());
    REQUIRE(result.has_value());
    CheckArchiveEqual(*result, original);
    CheckArchiveEqual(archive, original);
}

TEST_CASE("virtual_emi: sparse same-size overlay updates only the targeted slot") {
    const auto original = MakeArchive();
    auto archive = MakeArchive();
    const auto original_bytes = bof3::assets::formats::EncodeEmi(original);

    const auto files = MakeVfs({{"EMI/BIN/AREA001.EMI/0.BIN", ToBytes("new!!")}});
    const auto result = ResolveVirtualEmi(archive, files, "BIN\\Area001.emi", ClassifyByType());
    REQUIRE(result.has_value());

    const auto expected_payload = ToBytes("new!!");
    const auto& table_entry = result->entries[0];
    CHECK(table_entry.payload == expected_payload);
    CHECK(table_entry.size == expected_payload.size());
    CHECK(table_entry.first_word == FirstWord(expected_payload));
    CHECK(table_entry.ram_ptr == original.entries[0].ram_ptr);
    CHECK(table_entry.file_type == original.entries[0].file_type);
    CHECK(table_entry.table_unknown == original.entries[0].table_unknown);
    CHECK(table_entry.padding == original.entries[0].padding);
    CheckEntryEqual(result->entries[1], original.entries[1]);
    CheckEntryEqual(result->entries[2], original.entries[2]);
    CHECK(result->header_padding == original.header_padding);
    CHECK(result->trailing_padding == original.trailing_padding);
    CHECK(result->version == original.version);
    CHECK(result->magic == original.magic);

    const auto result_bytes = bof3::assets::formats::EncodeEmi(*result);
    const auto payload_at = static_cast<usize>(original.entries[0].offset);
    for (usize i = 0; i < original_bytes.size(); ++i) {
        const bool is_target_payload = i >= payload_at && i < payload_at + expected_payload.size();
        const bool is_target_first_word =
            i >= bof3::assets::formats::kEmiHeaderSize + 8 && i < bof3::assets::formats::kEmiHeaderSize + 12;
        if (!is_target_payload && !is_target_first_word) {
            REQUIRE(result_bytes[i] == original_bytes[i]);
        }
    }

    CheckArchiveEqual(archive, original);
    CheckEntryEqual(result->entries[1], original.entries[1]);
}

TEST_CASE("virtual_emi: resized overlay leaves original code and unknown fields untouched") {
    const auto original = MakeArchive();
    auto archive = MakeArchive();
    std::vector<std::byte> wide(bof3::assets::formats::kEmiSectorSize + 2, std::byte{0x44});
    const auto files =
        MakeVfs({{"emi/bin/area001.emi/0.bin", wide}, {"emi/bin/area001.emi/2.bin", ToBytes("resized-data")}});
    const auto result = ResolveVirtualEmi(archive, files, kArchivePath, ClassifyByType());
    REQUIRE(result.has_value());

    CHECK(result->entries[0].payload == wide);
    CHECK(result->entries[0].size == wide.size());
    CHECK(result->entries[0].first_word == 0x44444444);
    CHECK(result->entries[0].ram_ptr == original.entries[0].ram_ptr);
    CHECK(result->entries[0].file_type == original.entries[0].file_type);
    CHECK(result->entries[0].table_unknown == original.entries[0].table_unknown);
    CHECK(result->entries[0].padding == original.entries[0].padding);

    CheckEntryContentEqual(result->entries[1], original.entries[1]);
    CHECK(result->entries[2].payload == ToBytes("resized-data"));
    CHECK(result->entries[2].size == ToBytes("resized-data").size());
    CHECK(result->entries[2].first_word == FirstWord(ToBytes("resized-data")));
    CHECK(result->entries[2].ram_ptr == original.entries[2].ram_ptr);
    CHECK(result->entries[2].file_type == original.entries[2].file_type);
    CHECK(result->entries[2].table_unknown == original.entries[2].table_unknown);
    CHECK(result->entries[2].padding == original.entries[2].padding);
    CHECK(result->header_padding == original.header_padding);
    CHECK(result->trailing_padding == original.trailing_padding);

    const auto reparsed = bof3::assets::formats::ParseEmi(bof3::assets::formats::EncodeEmi(*result));
    CHECK(reparsed.entries[0].payload == wide);
    CHECK(reparsed.entries[1].offset == 3 * bof3::assets::formats::kEmiSectorSize);
    CHECK(reparsed.entries[1].payload == original.entries[1].payload);
    CHECK(reparsed.entries[1].first_word == original.entries[1].first_word);
    CHECK(reparsed.entries[1].file_type == original.entries[1].file_type);
    CHECK(reparsed.entries[1].table_unknown == original.entries[1].table_unknown);
    CHECK(reparsed.entries[2].payload == ToBytes("resized-data"));
    CheckArchiveEqual(archive, original);
}

TEST_CASE("virtual_emi: overlay for opaque code slot is refused atomically") {
    const auto original = MakeArchive();
    auto archive = MakeArchive();
    const auto files =
        MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("valid")}, {"emi/bin/area001.emi/1.bin", ToBytes("code!")}});
    const auto result = ResolveVirtualEmi(archive, files, kArchivePath, ClassifyByType());
    CheckError(result, VirtualEmiErrorCode::NotReplaceable);
    CHECK(bof3::assets::formats::EncodeEmi(archive) == bof3::assets::formats::EncodeEmi(original));
    CheckArchiveEqual(archive, original);
}

TEST_CASE("virtual_emi: invalid overlays, paths and callbacks fail atomically") {
    const auto original = MakeArchive();
    auto archive = MakeArchive();
    const auto expect_error = [&](const Vfs& files, std::string_view path, VirtualEmiErrorCode code,
                                  const EmiSlotClassifier& classify) {
        const auto result = ResolveVirtualEmi(archive, files, path, classify);
        CheckError(result, code);
        CheckArchiveEqual(archive, original);
    };

    expect_error(MakeVfs({{"emi/bin/area001.emi/0.txt", ToBytes("x")}}), kArchivePath,
                 VirtualEmiErrorCode::InvalidOverlay, ClassifyByType());
    expect_error(MakeVfs({{"emi/bin/area001.emi/slot.bin", ToBytes("x")}}), kArchivePath,
                 VirtualEmiErrorCode::InvalidOverlay, ClassifyByType());
    expect_error(MakeVfs({{"emi/bin/area001.emi/sub/0.bin", ToBytes("x")}}), kArchivePath,
                 VirtualEmiErrorCode::InvalidOverlay, ClassifyByType());
    expect_error(MakeVfs({{"emi/bin/area001.emi/3.bin", ToBytes("x")}}), kArchivePath,
                 VirtualEmiErrorCode::InvalidOverlay, ClassifyByType());
    expect_error(Vfs{}, "../area.emi", VirtualEmiErrorCode::InvalidPath, ClassifyByType());
    expect_error(MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("x")}}), kArchivePath,
                 VirtualEmiErrorCode::InvalidArgument, EmiSlotClassifier{});
    const EmiSlotClassifier unknown_kind = [](usize, const EmiEntry&) { return static_cast<EmiSlotKind>(0x7f); };
    expect_error(MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("x")}}), kArchivePath,
                 VirtualEmiErrorCode::InvalidArgument, unknown_kind);

    Vfs broken;
    broken.Add(std::make_shared<BrokenMount>());
    expect_error(broken, kArchivePath, VirtualEmiErrorCode::IoFailed, ClassifyByType());
}

TEST_CASE("virtual_emi: duplicate slot names and VFS conflicts are ambiguous") {
    const auto original = MakeArchive();
    auto archive = MakeArchive();
    const auto duplicate =
        MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("a")}, {"emi/bin/area001.emi/00.bin", ToBytes("b")}});
    CheckError(ResolveVirtualEmi(archive, duplicate, kArchivePath, ClassifyByType()),
               VirtualEmiErrorCode::AmbiguousOverlay);
    CheckArchiveEqual(archive, original);

    Vfs conflict;
    conflict.Add(MemoryMount({{"emi/bin/area001.emi/0.bin", ToBytes("a")}}), 1);
    conflict.Add(MemoryMount({{"emi/bin/area001.emi/0.bin", ToBytes("b")}}), 1);
    CheckError(ResolveVirtualEmi(archive, conflict, kArchivePath, ClassifyByType()),
               VirtualEmiErrorCode::AmbiguousOverlay);
    CheckArchiveEqual(archive, original);
}

TEST_CASE("virtual_emi: default overlay budgets reject huge declared sizes before opening") {
    const auto original = MakeArchive();
    auto archive = MakeArchive();

    auto huge_total_mount = std::make_shared<DeclaredSizeMount>(u64{512} * 1024 * 1024);
    Vfs huge_total;
    huge_total.Add(huge_total_mount);
    CheckError(ResolveVirtualEmi(archive, huge_total, kArchivePath, ClassifyByType()),
               VirtualEmiErrorCode::OversizeOverlay);
    CHECK(huge_total_mount->open_calls == 0);
    CheckArchiveEqual(archive, original);

    auto beyond_u32_mount = std::make_shared<DeclaredSizeMount>(u64{1} << 32);
    Vfs beyond_u32;
    beyond_u32.Add(beyond_u32_mount);
    CheckError(ResolveVirtualEmi(archive, beyond_u32, kArchivePath, ClassifyByType()),
               VirtualEmiErrorCode::OversizeOverlay);
    CHECK(beyond_u32_mount->open_calls == 0);
    CheckArchiveEqual(archive, original);

    auto per_slot_mount = std::make_shared<DeclaredSizeMount>(2048);
    Vfs per_slot_files;
    per_slot_files.Add(per_slot_mount);
    VirtualEmiOptions per_slot;
    per_slot.max_overlay_bytes = 1024;
    CheckError(ResolveVirtualEmi(archive, per_slot_files, kArchivePath, ClassifyByType(), per_slot),
               VirtualEmiErrorCode::OversizeOverlay);
    CHECK(per_slot_mount->open_calls == 0);
    CheckArchiveEqual(archive, original);
}

TEST_CASE("virtual_emi: overlay source must match stat before reading") {
    const auto original = MakeArchive();

    const std::pair<u64, u64> mismatches[] = {{4, 8}, {8, 4}};
    for (const auto& [declared, actual] : mismatches) {
        auto archive = MakeArchive();
        auto provider = std::make_shared<MismatchedSizeMount>(declared, actual);
        Vfs files;
        files.Add(provider);
        CheckError(ResolveVirtualEmi(archive, files, kArchivePath, ClassifyByType()), VirtualEmiErrorCode::IoFailed);
        CHECK(provider->Reads() == 0);
        CheckArchiveEqual(archive, original);
    }
}

TEST_CASE("virtual_emi: fixed layout keeps original payload lengths") {
    const auto original = MakeArchive();
    VirtualEmiOptions fixed;
    fixed.layout = EmiLayout::Fixed;

    auto archive = MakeArchive();
    const auto same_size = MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("new!!")}});
    const auto accepted = ResolveVirtualEmi(archive, same_size, kArchivePath, ClassifyByType(), fixed);
    REQUIRE(accepted.has_value());
    CHECK(accepted->entries[0].payload == ToBytes("new!!"));
    CheckArchiveEqual(archive, original);

    auto resized_archive = MakeArchive();
    const auto resized = MakeVfs({{"emi/bin/area001.emi/2.bin", ToBytes("resized-data")}});
    CheckError(ResolveVirtualEmi(resized_archive, resized, kArchivePath, ClassifyByType(), fixed),
               VirtualEmiErrorCode::InvalidOverlay);
    CheckArchiveEqual(resized_archive, original);
}

TEST_CASE("virtual_emi: per-slot and total overlay budgets fail atomically") {
    const auto original = MakeArchive();
    auto archive = MakeArchive();
    const auto files =
        MakeVfs({{"emi/bin/area001.emi/0.bin", ToBytes("abc")}, {"emi/bin/area001.emi/2.bin", ToBytes("de")}});

    VirtualEmiOptions per_slot;
    per_slot.max_overlay_bytes = 2;
    CheckError(ResolveVirtualEmi(archive, files, kArchivePath, ClassifyByType(), per_slot),
               VirtualEmiErrorCode::OversizeOverlay);
    CheckArchiveEqual(archive, original);

    VirtualEmiOptions total;
    total.max_total_overlay_bytes = 4;
    CheckError(ResolveVirtualEmi(archive, files, kArchivePath, ClassifyByType(), total),
               VirtualEmiErrorCode::OversizeOverlay);
    CheckArchiveEqual(archive, original);

    VirtualEmiOptions exact;
    exact.max_total_overlay_bytes = 5;
    const auto result = ResolveVirtualEmi(archive, files, kArchivePath, ClassifyByType(), exact);
    REQUIRE(result.has_value());
    CHECK(result->entries[0].payload == ToBytes("abc"));
    CHECK(result->entries[2].payload == ToBytes("de"));
    CheckEntryEqual(result->entries[1], original.entries[1]);
    CheckArchiveEqual(archive, original);
}

} // namespace
