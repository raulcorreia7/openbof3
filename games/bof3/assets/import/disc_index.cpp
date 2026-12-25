#include "disc_index.hpp"

#include <engine/core/bytes.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cstring>

namespace bof3::assets::import::disc {

SectorLayout StreamLayout(const io::ByteSource& source) {
    constexpr usize kSyncBytes = 12;
    constexpr usize kXaSubheaderBytes = 4;
    constexpr std::array<byte, kSyncBytes> kSync = {byte{0},    byte{0xFF}, byte{0xFF}, byte{0xFF},
                                                    byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
                                                    byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0}};
    std::array<byte, kSyncBytes> header{};
    if (io::ReadExact(source, 0, header)) {
        if (source.size() % kRawSectorStride == 0 && header == kSync) return {kRawSectorStride, kRawXaDataOffset};
        if (source.size() % kMode2SectorStride == 0 &&
            std::memcmp(header.data(), header.data() + kXaSubheaderBytes, kXaSubheaderBytes) == 0)
            return {kMode2SectorStride, kMode2XaDataOffset};
    }
    return {kSectorBytes, 0};
}

namespace {
struct Index {
    u64 sectors;
    std::vector<DiscFileEntry> pending;
    ankerl::unordered_dense::set<u32> seen;
    std::vector<DiscFileEntry> files;

    [[nodiscard]] bool Add(DiscFileEntry file, bool directory) {
        const auto count = (u64{file.size} + kSectorBytes - 1) / kSectorBytes;
        if (u64{file.lba} + count > sectors) return false;
        if (!directory)
            files.push_back(std::move(file));
        else {
            if (!count || !seen.insert(file.lba).second) return false;
            pending.push_back(std::move(file));
        }
        return true;
    }

    [[nodiscard]] bool Record(StrView parent, ByteSpan data) {
        using core::ReadLe;
        constexpr usize kMinDirRecordBytes = 34;
        constexpr usize kExtentLbaOffset = 2;
        constexpr usize kDataLengthOffset = 10;
        constexpr usize kFileFlagsOffset = 25;
        constexpr u8 kDirectoryFlag = 2u;
        constexpr usize kNameLenOffset = 32;
        constexpr usize kNameOffset = 33;
        if (data.size() < kMinDirRecordBytes) return false;
        const auto size = std::to_integer<usize>(data[kNameLenOffset]);
        if (size == 0 || size > data.size() - kNameOffset) return false;
        if (size == 1 && std::to_integer<u8>(data[kNameOffset]) < 2) return true;
        StrView name(reinterpret_cast<const char*>(data.data() + kNameOffset), size);
        name = name.substr(0, name.find(';'));
        if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\") != StrView::npos ||
            name.contains('\0'))
            return false;
        Str path(parent);
        if (!path.empty()) path += '/';
        path += Lowercase(name);
        return Add({std::move(path), *ReadLe<u32>(data, kExtentLbaOffset), *ReadLe<u32>(data, kDataLengthOffset)},
                   (std::to_integer<u8>(data[kFileFlagsOffset]) & kDirectoryFlag) != 0);
    }

    [[nodiscard]] bool Directory(const Image& image, const DiscFileEntry& folder) {
        std::array<byte, kSectorBytes> sector{};
        u64 remaining = folder.size;
        for (u64 lba = folder.lba; remaining; ++lba) {
            if (!io::ReadExact(*image.source, image.layout.Offset(lba), sector)) return false;
            const auto used = static_cast<usize>(std::min<u64>(sector.size(), remaining));
            auto data = ByteSpan(sector).first(used);
            while (!data.empty() && data.front() != byte{0}) {
                const auto count = std::to_integer<usize>(data.front());
                if (count > data.size() || !Record(folder.path, data.first(count))) return false;
                data = data.subspan(count);
            }
            remaining -= used;
        }
        return true;
    }
};
} // namespace

Expected<std::vector<DiscFileEntry>, Str> ImageFiles(const Image& image) {
    Index index{image.source->size() / image.layout.stride, {}, {}, {}};
    if (!index.Add({{}, image.root_lba, image.root_size}, true)) return std::unexpected("invalid ISO root extent");
    while (!index.pending.empty()) {
        auto folder = std::move(index.pending.back());
        index.pending.pop_back();
        if (!index.Directory(image, folder)) return std::unexpected("invalid ISO directory: " + folder.path);
    }
    std::ranges::sort(index.files, {}, &DiscFileEntry::path);
    return std::move(index.files);
}
} // namespace bof3::assets::import::disc
