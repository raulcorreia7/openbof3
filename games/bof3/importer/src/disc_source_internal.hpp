#pragma once

#include <bof3/importer/disc_source.hpp>

#include "disc_location.hpp"

#include <ankerl/unordered_dense.h>
#include <filesystem>
#include <memory>
#include <vector>

namespace bof3::importer::disc_src {

namespace fs = std::filesystem;
using io::byte_source;
using io::read_error;

class SectorFile final : public byte_source {
public:
    SectorFile(std::shared_ptr<const byte_source> image, u64 lba, u64 size, disc::SectorLayout layout);

    [[nodiscard]] u64 size() const noexcept override;
    [[nodiscard]] Expected<usize, read_error> read_at(u64 offset, MutByteSpan out) const override;

private:
    std::shared_ptr<const byte_source> source_;
    u64 lba_;
    u64 size_;
    disc::SectorLayout layout_;
};

using Paths = ankerl::unordered_dense::map<Str, fs::path>;
using Names = ankerl::unordered_dense::map<Str, usize>;

struct Index {
    std::vector<DiscFileEntry> entries;
    Paths local;
    Names by_path;

    [[nodiscard]] Expected<void, Str> overlay(const disc::Location& location);
};

bool is_stream(StrView name);
Expected<Index, Str> index_files(const disc::Location& location);

} // namespace bof3::importer::disc_src
