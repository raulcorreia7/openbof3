#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/vfs/chunked_source.hpp>

#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace io {

// Both byte positions are inclusive, as in an HTTP Range header.
struct HttpByteRange {
    core::u64 first;
    core::u64 last;
};

struct HttpRangeResponse {
    static constexpr core::u16 kOK = 200u;
    static constexpr core::u16 kPartialContent = 206u;
    static constexpr core::u16 kPreconditionFailed = 412u;

    core::u16 status = 0u;
    std::vector<core::byte> body{};
    core::Str etag{};
};

struct HttpRequestOptions {
    core::Opt<HttpByteRange> range{};
    core::StrView if_match{};
    core::StrView if_range{};
};

using HttpRangeTransport =
    std::function<core::Expected<HttpRangeResponse, ReadError>(core::StrView url, core::Opt<HttpByteRange> range)>;
using HttpConditionalTransport =
    std::function<core::Expected<HttpRangeResponse, ReadError>(core::StrView url, const HttpRequestOptions& req)>;

class RemoteRangeDiscSource final : public ByteSource {
public:
    [[nodiscard]] static core::Expected<std::shared_ptr<RemoteRangeDiscSource>, VfsError>
    Connect(core::Str base_url, HttpRangeTransport transport);
    [[nodiscard]] static core::Expected<std::shared_ptr<RemoteRangeDiscSource>, VfsError>
    ConnectConditional(core::Str base_url, HttpConditionalTransport transport);

    [[nodiscard]] core::u64 size() const noexcept override { return m_source.size(); }
    [[nodiscard]] core::u32 SectorSize() const noexcept { return m_sector_size; }
    [[nodiscard]] core::StrView SHA256() const noexcept { return m_sha256; }
    [[nodiscard]] core::StrView ETag() const noexcept { return m_etag; }
    [[nodiscard]] ChunkedStreamStats Stats() const noexcept { return m_source.Stats(); }
    [[nodiscard]] core::Expected<core::usize, ReadError> ReadAt(core::u64 offset,
                                                                core::MutByteSpan out) const override {
        return m_source.ReadAt(offset, out);
    }

private:
    RemoteRangeDiscSource(core::u64 size, core::u32 sector_size, core::StrView sha256, core::StrView etag,
                          RangeFetchFn fetch);

    ChunkedRangeSource m_source;
    core::u32 m_sector_size;
    core::Str m_sha256;
    core::Str m_etag;
};

class RemoteVfsMount final : public Mount {
public:
    [[nodiscard]] static core::Expected<std::shared_ptr<RemoteVfsMount>, VfsError>
    Connect(core::Str base_url, HttpRangeTransport transport);
    [[nodiscard]] static core::Expected<std::shared_ptr<RemoteVfsMount>, VfsError>
    ConnectConditional(core::Str base_url, HttpConditionalTransport transport);

    [[nodiscard]] core::Expected<EntryInfo, VfsError> Stat(core::StrView path) const override;
    [[nodiscard]] core::Expected<std::unique_ptr<ByteSource>, VfsError> Open(core::StrView path) const override;
    [[nodiscard]] core::Expected<std::vector<DirEntry>, VfsError> List(core::StrView directory) const override;

private:
    RemoteVfsMount() = default;

    core::Str m_prefix;
    HttpConditionalTransport m_transport;
    std::vector<std::pair<core::Str, EntryInfo>> m_entries;
};

} // namespace io
