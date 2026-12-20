#pragma once

#include <openbof3/sdk/types.hpp>

#include <filesystem>
#include <fstream>
#include <utility>
#include <vector>

namespace openbof3::sdk::test {

// Store small synthetic archives without a dependency on a ZIP writer.
inline u32 crc32_bytes(StrView data) noexcept {
    u32 crc = 0xFFFF'FFFFu;
    for (const char ch : data) {
        crc ^= static_cast<u8>(ch);
        for (int bit = 0; bit < 8; ++bit) {
            const u32 mask = static_cast<u32>(-(static_cast<i32>(crc & 1u)));
            crc = (crc >> 1u) ^ (0xEDB8'8320u & mask);
        }
    }
    return ~crc;
}

inline void write_stored_zip(const std::filesystem::path& path, const std::vector<std::pair<Str, Str>>& files) {
    std::vector<u8> out;
    auto push16 = [&](u16 v) {
        out.push_back(static_cast<u8>(v & 0xFFu));
        out.push_back(static_cast<u8>((static_cast<u32>(v) >> 8u) & 0xFFu));
    };
    auto push32 = [&](u32 v) {
        out.push_back(static_cast<u8>(v & 0xFFu));
        out.push_back(static_cast<u8>((v >> 8u) & 0xFFu));
        out.push_back(static_cast<u8>((v >> 16u) & 0xFFu));
        out.push_back(static_cast<u8>((v >> 24u) & 0xFFu));
    };
    auto push_str = [&](StrView s) {
        for (const char ch : s) out.push_back(static_cast<u8>(ch));
    };

    struct CentralEntry {
        Str name;
        u32 crc;
        u32 size;
        u32 offset;
    };
    std::vector<CentralEntry> central;

    for (const auto& [name, content] : files) {
        const auto offset = static_cast<u32>(out.size());
        const u32 crc = crc32_bytes(content);
        const auto sz = static_cast<u32>(content.size());
        push32(0x0403'4B50u); // Local file header signature
        push16(20u);          // Version needed
        push16(0u);           // Flags
        push16(0u);           // Stored
        push16(0u);           // Mod time
        push16(0x0021u);      // Mod date (1980-01-01)
        push32(crc);
        push32(sz);
        push32(sz);
        push16(static_cast<u16>(name.size()));
        push16(0u);
        push_str(name);
        push_str(content);
        central.push_back(CentralEntry{name, crc, sz, offset});
    }

    const auto cd_offset = static_cast<u32>(out.size());
    for (const CentralEntry& e : central) {
        push32(0x0201'4B50u); // Central directory header signature
        push16(0x0314u);      // Version made by (UNIX, 2.0)
        push16(20u);          // Version needed
        push16(0u);           // Flags
        push16(0u);           // Stored
        push16(0u);           // Mod time
        push16(0x0021u);      // Mod date
        push32(e.crc);
        push32(e.size);
        push32(e.size);
        push16(static_cast<u16>(e.name.size()));
        push16(0u);
        push16(0u);
        push16(0u);
        push16(0u);
        push32(0u);
        push32(e.offset);
        push_str(e.name);
    }
    const auto cd_size = static_cast<u32>(out.size()) - cd_offset;
    push32(0x0605'4B50u); // End of central directory signature
    push16(0u);
    push16(0u);
    push16(static_cast<u16>(central.size()));
    push16(static_cast<u16>(central.size()));
    push32(cd_size);
    push32(cd_offset);
    push16(0u);

    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
}

} // namespace openbof3::sdk::test
