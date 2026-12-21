#include "disc_index.hpp"

#include <foundation/base/bytes.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cstring>

namespace bof3::legacy::disc {

SectorLayout stream_layout(const foundation::io::byte_source& source) {
    constexpr std::array<byte, 12> sync = {byte{0},    byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
                                           byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0}};
    std::array<byte, 12> header{};
    if (foundation::io::read_exact(source, 0, header)) {
        if (source.size() % 2352 == 0 && header == sync) return {2352, 24};
        if (source.size() % 2336 == 0 && std::memcmp(header.data(), header.data() + 4, 4) == 0) return {2336, 8};
    }
    return {sector_bytes, 0};
}

namespace {
struct Index {
    u64 sectors;
    std::vector<DiscFileEntry> pending;
    ankerl::unordered_dense::set<u32> seen;
    std::vector<DiscFileEntry> files;

    [[nodiscard]] bool add(DiscFileEntry file, bool directory) {
        const auto count = (u64{file.size} + sector_bytes - 1) / sector_bytes;
        if (u64{file.lba} + count > sectors) return false;
        if (!directory)
            files.push_back(std::move(file));
        else {
            if (!count || !seen.insert(file.lba).second) return false;
            pending.push_back(std::move(file));
        }
        return true;
    }

    [[nodiscard]] bool record(StrView parent, ByteSpan data) {
        using foundation::base::read_le;
        if (data.size() < 34) return false;
        const auto size = std::to_integer<usize>(data[32]);
        if (size == 0 || size > data.size() - 33) return false;
        if (size == 1 && std::to_integer<u8>(data[33]) < 2) return true;
        StrView name(reinterpret_cast<const char*>(data.data() + 33), size);
        name = name.substr(0, name.find(';'));
        if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\") != StrView::npos ||
            name.contains('\0'))
            return false;
        Str path(parent);
        if (!path.empty()) path += '/';
        path += lowercase(name);
        return add({std::move(path), *read_le<u32>(data, 2), *read_le<u32>(data, 10)},
                   (std::to_integer<u8>(data[25]) & 2u) != 0);
    }

    [[nodiscard]] bool directory(const Image& image, const DiscFileEntry& folder) {
        std::array<byte, sector_bytes> sector{};
        u64 remaining = folder.size;
        for (u64 lba = folder.lba; remaining; ++lba) {
            if (!foundation::io::read_exact(*image.source, image.layout.offset(lba), sector)) return false;
            const auto used = static_cast<usize>(std::min<u64>(sector.size(), remaining));
            auto data = ByteSpan(sector).first(used);
            while (!data.empty() && data.front() != byte{0}) {
                const auto count = std::to_integer<usize>(data.front());
                if (count > data.size() || !record(folder.path, data.first(count))) return false;
                data = data.subspan(count);
            }
            remaining -= used;
        }
        return true;
    }
};
} // namespace

Expected<std::vector<DiscFileEntry>, Str> image_files(const Image& image) {
    Index index{image.source->size() / image.layout.stride, {}, {}, {}};
    if (!index.add({{}, image.root_lba, image.root_size}, true)) return std::unexpected("invalid ISO root extent");
    while (!index.pending.empty()) {
        auto folder = std::move(index.pending.back());
        index.pending.pop_back();
        if (!index.directory(image, folder)) return std::unexpected("invalid ISO directory: " + folder.path);
    }
    std::ranges::sort(index.files, {}, &DiscFileEntry::path);
    return std::move(index.files);
}
} // namespace bof3::legacy::disc
