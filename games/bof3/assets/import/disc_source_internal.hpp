#pragma once

#include <bof3/assets/import/disc_source.hpp>

#include "disc_location.hpp"

#include <ankerl/unordered_dense.h>
#include <filesystem>
#include <memory>
#include <vector>

namespace bof3::assets::import::disc_src {

namespace fs = std::filesystem;
using io::ByteSource;
using io::ReadError;

class SectorFile final : public ByteSource {
public:
    SectorFile(std::shared_ptr<const ByteSource> image, u64 lba, u64 size, disc::SectorLayout layout);

    [[nodiscard]] u64 size() const noexcept override;
    [[nodiscard]] Expected<usize, ReadError> ReadAt(u64 offset, MutByteSpan out) const override;

private:
    std::shared_ptr<const ByteSource> m_source;
    u64 m_lba;
    u64 m_size;
    disc::SectorLayout m_layout;
};

using Paths = ankerl::unordered_dense::map<Str, fs::path>;
using Names = ankerl::unordered_dense::map<Str, usize>;

struct Index {
    std::vector<DiscFileEntry> entries;
    Paths local;
    Names by_path;

    [[nodiscard]] Expected<void, Str> Overlay(const disc::Location& location);
};

bool IsStream(StrView name);
Expected<Index, Str> IndexFiles(const disc::Location& location);
Expected<Index, Str> IndexFiles(const disc::Location& location, std::vector<DiscFileEntry> image_entries);

} // namespace bof3::assets::import::disc_src
