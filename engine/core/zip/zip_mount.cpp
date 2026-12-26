#include <engine/core/zip/zip_mount.hpp>

#include "zip_directory.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>
#include <zlib.h>
#if defined(ENGINE_ZIP_HAS_ZSTD)
  #include <zstd.h>
#endif

using namespace core;

namespace io {
namespace {

using io::VfsError;

constexpr usize kStreamBufferBytes = usize{32} * kBytesPerKiB;

// Bound auxiliary storage independently of the uncompressed size. A single
// spill byte lets a full output buffer distinguish a final block from excess data.
std::expected<void, VfsError> InflateFile(const io::ByteSource& source, const zip::Entry& entry,
                                          std::span<std::byte> output) {
    z_stream stream{};
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) return std::unexpected(VfsError::Io);
    struct Cleanup {
        z_stream& stream;
        ~Cleanup() { inflateEnd(&stream); }
    } guard{stream};

    std::array<std::byte, kStreamBufferBytes> buffer;
    Bytef spill{};
    auto offset = entry.offset;
    auto remaining = entry.compressed_size;
    for (;;) {
        if (stream.avail_in == 0 && remaining != 0) {
            const auto count = static_cast<usize>(std::min<u64>(remaining, buffer.size()));
            if (!io::ReadExact(source, offset, std::span(buffer).first(count))) return std::unexpected(VfsError::Io);
            offset += count;
            remaining -= count;
            stream.next_in = reinterpret_cast<Bytef*>(buffer.data());
            stream.avail_in = static_cast<uInt>(count);
        }

        const auto capacity =
            output.empty() ? 1u : static_cast<uInt>(std::min<usize>(output.size(), std::numeric_limits<uInt>::max()));
        stream.next_out = output.empty() ? &spill : reinterpret_cast<Bytef*>(output.data());
        stream.avail_out = capacity;
        const int status = inflate(&stream, Z_NO_FLUSH);
        const auto written = capacity - stream.avail_out;
        if (written > output.size()) return std::unexpected(VfsError::Corrupt);
        output = output.subspan(written);
        if (status == Z_STREAM_END) break;
        if (status != Z_OK) return std::unexpected(VfsError::Corrupt);
    }
    if (remaining || stream.avail_in || !output.empty()) return std::unexpected(VfsError::Corrupt);
    return {};
}

#if defined(ENGINE_ZIP_HAS_ZSTD)
std::expected<void, VfsError> DecompressZstdFile(const io::ByteSource& source, const zip::Entry& entry,
                                                 std::span<std::byte> output) {
    ZSTD_DStream* dstream = ZSTD_createDStream();
    if (dstream == nullptr) return std::unexpected(VfsError::Io);
    struct Cleanup {
        ZSTD_DStream* s;
        ~Cleanup() { ZSTD_freeDStream(s); }
    } guard{dstream};
    if (ZSTD_isError(ZSTD_initDStream(dstream))) return std::unexpected(VfsError::Io);

    std::array<std::byte, kStreamBufferBytes> buffer;
    std::byte spill{};
    ZSTD_inBuffer in{buffer.data(), 0u, 0u};
    auto offset = entry.offset;
    auto remaining = entry.compressed_size;
    usize last_ret = 1u;

    for (;;) {
        if (in.pos == in.size) {
            if (remaining == 0u) break;
            const auto count = static_cast<usize>(std::min<u64>(remaining, buffer.size()));
            if (!io::ReadExact(source, offset, std::span(buffer).first(count))) return std::unexpected(VfsError::Io);
            offset += count;
            remaining -= count;
            in = ZSTD_inBuffer{buffer.data(), count, 0u};
        }

        const bool using_spill = output.empty();
        ZSTD_outBuffer out{using_spill ? static_cast<void*>(&spill) : static_cast<void*>(output.data()),
                           using_spill ? 1u : output.size(), 0u};
        last_ret = ZSTD_decompressStream(dstream, &out, &in);
        if (ZSTD_isError(last_ret)) return std::unexpected(VfsError::Corrupt);
        if (using_spill) {
            if (out.pos != 0u) return std::unexpected(VfsError::Corrupt);
        } else {
            output = output.subspan(out.pos);
        }
        if (last_ret == 0u) break;
    }

    if (last_ret != 0u || remaining != 0u || in.pos != in.size || !output.empty()) {
        return std::unexpected(VfsError::Corrupt);
    }
    return {};
}
#endif

class ZipMount final : public io::Mount {
public:
    ZipMount(std::shared_ptr<const io::ByteSource> source, zip::Directory directory)
        : m_source(std::move(source)), m_directory(std::move(directory)) {}

    std::expected<io::EntryInfo, VfsError> Stat(std::string_view path) const override {
        if (const auto i = m_directory.names.find(path)) return io::EntryInfo{m_directory.entries[*i].size, false};
        if (m_directory.names.IsDirectory(path)) return io::EntryInfo{0, true};
        return std::unexpected(VfsError::NotFound);
    }

    std::expected<std::unique_ptr<io::ByteSource>, VfsError> Open(std::string_view path) const override {
        const auto i = m_directory.names.find(path);
        if (!i) return std::unexpected(VfsError::NotFound);
        const auto& item = m_directory.entries[*i];
        std::vector<std::byte> bytes(static_cast<usize>(item.size));
        switch (item.method) {
        case zip::CompressionMethod::Stored:
            if (!io::ReadExact(*m_source, item.offset, bytes)) return std::unexpected(VfsError::Io);
            break;
        case zip::CompressionMethod::Deflate:
            if (auto result = InflateFile(*m_source, item, bytes); !result) return std::unexpected(result.error());
            break;
        case zip::CompressionMethod::Zstd:
#if defined(ENGINE_ZIP_HAS_ZSTD)
            if (auto result = DecompressZstdFile(*m_source, item, bytes); !result)
                return std::unexpected(result.error());
            break;
#else
            return std::unexpected(VfsError::Corrupt);
#endif
        }
        if (crc32_z(0, reinterpret_cast<const Bytef*>(bytes.data()), bytes.size()) != item.crc)
            return std::unexpected(VfsError::Corrupt);
        return std::make_unique<io::MemorySource>(std::move(bytes));
    }

    std::expected<std::vector<io::DirEntry>, VfsError> List(std::string_view path) const override {
        return m_directory.names.List(path);
    }

private:
    std::shared_ptr<const io::ByteSource> m_source;
    zip::Directory m_directory;
};

} // namespace

std::expected<std::shared_ptr<const io::Mount>, VfsError> MakeZipMount(std::shared_ptr<const io::ByteSource> source,
                                                                       ZipLimits limits) {
    if (!source) return std::unexpected(VfsError::Io);
    auto index = zip::ReadDirectory(*source, limits);
    if (!index) return std::unexpected(index.error());
    return std::make_shared<const ZipMount>(std::move(source), std::move(*index));
}

} // namespace io
