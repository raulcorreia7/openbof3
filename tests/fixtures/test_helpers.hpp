#pragma once

#include <engine/core/scalars.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fixtures {

// Each test owns a fresh directory, even when several presets run concurrently.
class TemporaryDirectory {
public:
    TemporaryDirectory() {
        const auto root = std::filesystem::temp_directory_path();
        std::random_device random;
        do {
            m_directory = root / ("engine_test_" + std::to_string(random()));
        } while (!std::filesystem::create_directory(m_directory));
    }
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;
    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(m_directory, ignored);
    }

    [[nodiscard]] std::filesystem::path Path() const { return m_directory; }

private:
    std::filesystem::path m_directory;
};

inline void WriteBinaryFile(const std::filesystem::path& path, core::ByteSpan data) {
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!data.empty()) {
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
}

inline void WriteTextFile(const std::filesystem::path& path, std::string_view text) {
    const auto* ptr = reinterpret_cast<const core::byte*>(text.data());
    WriteBinaryFile(path, core::ByteSpan{ptr, text.size()});
}

[[nodiscard]] inline std::vector<core::byte> ReadHostFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return {};
    const auto size = in.tellg();
    if (size <= 0) return {};
    std::vector<core::byte> bytes(static_cast<core::usize>(size));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(bytes.data()), size);
    return bytes;
}

[[nodiscard]] inline std::vector<core::byte> ToBytes(std::string_view text) {
    const auto* ptr = reinterpret_cast<const core::byte*>(text.data());
    return {ptr, ptr + text.size()};
}

[[nodiscard]] inline std::string ToText(core::ByteSpan bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

inline void AppendLe16(std::vector<core::byte>& out, core::u16 v) {
    out.push_back(static_cast<core::byte>(v & 0xFFu));
    out.push_back(static_cast<core::byte>((v >> 8u) & 0xFFu));
}

inline void AppendLe32(std::vector<core::byte>& out, core::u32 v) {
    out.push_back(static_cast<core::byte>(v & 0xFFu));
    out.push_back(static_cast<core::byte>((v >> 8u) & 0xFFu));
    out.push_back(static_cast<core::byte>((v >> 16u) & 0xFFu));
    out.push_back(static_cast<core::byte>((v >> 24u) & 0xFFu));
}

inline void PutLe16(std::span<core::byte> buf, core::usize off, core::u16 v) {
    buf[off] = static_cast<core::byte>(v & 0xFFu);
    buf[off + 1u] = static_cast<core::byte>((v >> 8u) & 0xFFu);
}

inline void PutLe32(std::span<core::byte> buf, core::usize off, core::u32 v) {
    buf[off] = static_cast<core::byte>(v & 0xFFu);
    buf[off + 1u] = static_cast<core::byte>((v >> 8u) & 0xFFu);
    buf[off + 2u] = static_cast<core::byte>((v >> 16u) & 0xFFu);
    buf[off + 3u] = static_cast<core::byte>((v >> 24u) & 0xFFu);
}

using Ktx2Metadata = std::initializer_list<std::pair<std::string_view, std::string_view>>;

struct Ktx2Extent {
    core::u32 width = 1u;
    core::u32 height = 1u;
    core::u32 levels = 1u;
};

[[nodiscard]] inline std::vector<core::byte> Ktx2Header(core::u32 format, Ktx2Extent extent, core::u32 scheme,
                                                        Ktx2Metadata metadata) {
    auto image = ToBytes("\xABKTX 20\xBB\r\n\x1A\n");
    const core::usize count = extent.levels == 0u ? 1u : extent.levels;
    image.resize(80u + count * 24u);
    PutLe32(image, 12u, format);
    PutLe32(image, 16u, 1u);
    PutLe32(image, 20u, extent.width);
    PutLe32(image, 24u, extent.height);
    PutLe32(image, 36u, 1u);
    PutLe32(image, 40u, extent.levels);
    PutLe32(image, 44u, scheme);
    if (metadata.size() == 0u) return image;
    const auto offset = image.size();
    for (const auto& [key, value] : metadata) {
        AppendLe32(image, static_cast<core::u32>(key.size() + value.size() + 2u));
        for (auto text : {key, value}) {
            const auto bytes = std::as_bytes(std::span{text});
            image.insert(image.end(), bytes.begin(), bytes.end());
            image.push_back(core::byte{});
        }
        constexpr auto kAlignment = sizeof(core::u32);
        image.resize((image.size() + kAlignment - 1u) / kAlignment * kAlignment);
    }
    PutLe32(image, 56u, static_cast<core::u32>(offset));
    PutLe32(image, 60u, static_cast<core::u32>(image.size() - offset));
    return image;
}

inline void PutBe16(std::span<core::byte> buf, core::usize off, core::u16 v) {
    buf[off] = static_cast<core::byte>((v >> 8u) & 0xFFu);
    buf[off + 1u] = static_cast<core::byte>(v & 0xFFu);
}

[[nodiscard]] inline core::u32 Crc32Ieee(core::ByteSpan data) noexcept {
    core::u32 crc = 0xFFFFFFFFu;
    for (const core::byte b : data) {
        crc ^= static_cast<core::u8>(b);
        for (int i = 0; i < 8; ++i) {
            crc = (crc & 1u) != 0u ? ((crc >> 1u) ^ 0xEDB88320u) : (crc >> 1u);
        }
    }
    return ~crc;
}

struct StoredZipEntry {
    std::string_view name;
    core::ByteSpan data;
};

[[nodiscard]] inline std::vector<core::byte> BuildStoredZip(std::span<const StoredZipEntry> entries) {
    std::vector<core::byte> out;
    struct CentralRecord {
        std::string_view name;
        core::u32 crc = 0u;
        core::u32 size = 0u;
        core::u32 offset = 0u;
    };
    std::vector<CentralRecord> records;
    records.reserve(entries.size());

    for (const auto& entry : entries) {
        const auto offset = static_cast<core::u32>(out.size());
        const auto crc = Crc32Ieee(entry.data);
        const auto size = static_cast<core::u32>(entry.data.size());
        const auto name_len = static_cast<core::u16>(entry.name.size());

        AppendLe32(out, 0x04034B50u);
        AppendLe16(out, 20u);
        AppendLe16(out, 0u);
        AppendLe16(out, 0u);
        AppendLe16(out, 0u);
        AppendLe16(out, 0u);
        AppendLe32(out, crc);
        AppendLe32(out, size);
        AppendLe32(out, size);
        AppendLe16(out, name_len);
        AppendLe16(out, 0u);
        for (const char c : entry.name) out.push_back(static_cast<core::byte>(c));
        out.insert(out.end(), entry.data.begin(), entry.data.end());
        records.push_back({entry.name, crc, size, offset});
    }

    const auto cd_offset = static_cast<core::u32>(out.size());
    for (const auto& rec : records) {
        const auto name_len = static_cast<core::u16>(rec.name.size());
        AppendLe32(out, 0x02014B50u);
        AppendLe16(out, 20u);
        AppendLe16(out, 20u);
        AppendLe16(out, 0u);
        AppendLe16(out, 0u);
        AppendLe16(out, 0u);
        AppendLe16(out, 0u);
        AppendLe32(out, rec.crc);
        AppendLe32(out, rec.size);
        AppendLe32(out, rec.size);
        AppendLe16(out, name_len);
        AppendLe16(out, 0u);
        AppendLe16(out, 0u);
        AppendLe16(out, 0u);
        AppendLe16(out, 0u);
        AppendLe32(out, 0u);
        AppendLe32(out, rec.offset);
        for (const char c : rec.name) out.push_back(static_cast<core::byte>(c));
    }

    const auto cd_size = static_cast<core::u32>(out.size()) - cd_offset;
    const auto count = static_cast<core::u16>(records.size());
    AppendLe32(out, 0x06054B50u);
    AppendLe16(out, 0u);
    AppendLe16(out, 0u);
    AppendLe16(out, count);
    AppendLe16(out, count);
    AppendLe32(out, cd_size);
    AppendLe32(out, cd_offset);
    AppendLe16(out, 0u);
    return out;
}

inline void WriteStoredZip(const std::filesystem::path& path, std::span<const StoredZipEntry> entries) {
    WriteBinaryFile(path, BuildStoredZip(entries));
}

inline void WriteStoredZipText(const std::filesystem::path& path,
                               std::initializer_list<std::pair<std::string_view, std::string_view>> text_entries) {
    std::vector<StoredZipEntry> entries;
    entries.reserve(text_entries.size());
    for (const auto& [name, text] : text_entries) {
        const auto* ptr = reinterpret_cast<const core::byte*>(text.data());
        entries.push_back({name, core::ByteSpan{ptr, text.size()}});
    }
    WriteStoredZip(path, entries);
}

[[nodiscard]] inline std::optional<std::string> GetEnvOpt(const char* name) {
    if (const char* v = std::getenv(name); v != nullptr && v[0] != '\0') return std::string(v);
    return std::nullopt;
}

} // namespace fixtures
