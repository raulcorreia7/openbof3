#include <foundation/archive/zip_mount.hpp>

#include "zip_directory.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>
#include <zlib.h>

namespace foundation::archive {
namespace {

using io::vfs_error;

// Bound auxiliary storage independently of the uncompressed size. A single
// spill byte lets a full output buffer distinguish a final block from excess data.
std::expected<void, vfs_error> inflate_file(const io::byte_source& source, const zip::entry& entry,
                                            std::span<std::byte> output) {
    z_stream stream{};
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) return std::unexpected(vfs_error::io);
    struct cleanup {
        z_stream& stream;
        ~cleanup() { inflateEnd(&stream); }
    } guard{stream};

    std::array<std::byte, 32768> buffer;
    Bytef spill{};
    auto offset = entry.offset;
    auto remaining = entry.compressed_size;
    for (;;) {
        if (stream.avail_in == 0 && remaining != 0) {
            const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(remaining, buffer.size()));
            if (!io::read_exact(source, offset, std::span(buffer).first(count))) return std::unexpected(vfs_error::io);
            offset += count;
            remaining -= count;
            stream.next_in = reinterpret_cast<Bytef*>(buffer.data());
            stream.avail_in = static_cast<uInt>(count);
        }

        const auto capacity =
            output.empty() ? 1u
                           : static_cast<uInt>(std::min<std::size_t>(output.size(), std::numeric_limits<uInt>::max()));
        stream.next_out = output.empty() ? &spill : reinterpret_cast<Bytef*>(output.data());
        stream.avail_out = capacity;
        const int status = inflate(&stream, Z_NO_FLUSH);
        const auto written = capacity - stream.avail_out;
        if (written > output.size()) return std::unexpected(vfs_error::corrupt);
        output = output.subspan(written);
        if (status == Z_STREAM_END) break;
        if (status != Z_OK) return std::unexpected(vfs_error::corrupt);
    }
    if (remaining || stream.avail_in || !output.empty()) return std::unexpected(vfs_error::corrupt);
    return {};
}

class zip_mount final : public io::mount {
public:
    zip_mount(std::shared_ptr<const io::byte_source> source, zip::directory directory)
        : source_(std::move(source)), directory_(std::move(directory)) {}

    std::expected<io::entry_info, vfs_error> stat(std::string_view path) const override {
        if (const auto i = directory_.names.find(path)) return io::entry_info{directory_.entries[*i].size, false};
        if (directory_.names.is_directory(path)) return io::entry_info{0, true};
        return std::unexpected(vfs_error::not_found);
    }

    std::expected<std::unique_ptr<io::byte_source>, vfs_error> open(std::string_view path) const override {
        const auto i = directory_.names.find(path);
        if (!i) return std::unexpected(vfs_error::not_found);
        const auto& item = directory_.entries[*i];
        std::vector<std::byte> bytes(static_cast<std::size_t>(item.size));
        if (item.deflated) {
            if (auto result = inflate_file(*source_, item, bytes); !result) return std::unexpected(result.error());
        } else if (!io::read_exact(*source_, item.offset, bytes)) {
            return std::unexpected(vfs_error::io);
        }
        if (crc32_z(0, reinterpret_cast<const Bytef*>(bytes.data()), bytes.size()) != item.crc)
            return std::unexpected(vfs_error::corrupt);
        return std::make_unique<io::memory_source>(std::move(bytes));
    }

    std::expected<std::vector<io::dir_entry>, vfs_error> list(std::string_view path) const override {
        return directory_.names.list(path);
    }

private:
    std::shared_ptr<const io::byte_source> source_;
    zip::directory directory_;
};

} // namespace

std::expected<std::shared_ptr<const io::mount>, vfs_error> make_zip_mount(std::shared_ptr<const io::byte_source> source,
                                                                          zip_limits limits) {
    if (!source) return std::unexpected(vfs_error::io);
    auto index = zip::read_directory(*source, limits);
    if (!index) return std::unexpected(index.error());
    return std::make_shared<const zip_mount>(std::move(source), std::move(*index));
}

} // namespace foundation::archive
