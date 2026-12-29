#include "disc_index.hpp"

#include <engine/platform/iso/mount.hpp>

#include <algorithm>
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

Expected<std::vector<DiscFileEntry>, Str> ImageFiles(const Image& image) {
    std::vector<platform::IsoFileRecord> records;
    if (!platform::MakeIsoMount(image.source, &records)) {
        return std::unexpected("invalid ISO directory");
    }
    std::vector<DiscFileEntry> files;
    files.reserve(records.size());
    for (auto& rec : records) {
        files.push_back(DiscFileEntry{std::move(rec.path), rec.lba, rec.size});
    }
    std::ranges::sort(files, {}, &DiscFileEntry::path);
    return files;
}

} // namespace bof3::assets::import::disc
