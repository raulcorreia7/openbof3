#include <engine/core/bytes.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>
#include <zlib.h>
#include <zstd.h>

namespace io {

namespace {

struct CCtxDeleter {
    void operator()(ZSTD_CCtx* ctx) const noexcept {
        if (ctx != nullptr) ZSTD_freeCCtx(ctx);
    }
};

[[nodiscard]] ZSTD_CCtx* ThreadLocalCCtx() noexcept {
    thread_local std::unique_ptr<ZSTD_CCtx, CCtxDeleter> ctx{ZSTD_createCCtx()};
    return ctx.get();
}

// Older browser caches and save slots used a size-prefixed zlib frame.
constexpr core::u32 kLegacyWebMagic = core::LoadLe<core::u32>("OBZ1");

[[nodiscard]] Expected<std::vector<byte>, ZstdError> InflateLegacyState(ByteSpan input, usize limit) {
    constexpr usize kHeaderSize = sizeof(kLegacyWebMagic) + sizeof(u64);
    const auto size = core::ReadLe<u64>(input, sizeof(kLegacyWebMagic));
    if (!size || !std::in_range<uLong>(input.size())) return std::unexpected(ZstdError::InvalidInput);
    if (*size > limit || !std::in_range<uLongf>(*size)) return std::unexpected(ZstdError::OutputTooLarge);
    const auto payload = input.subspan(kHeaderSize);
    auto consumed = static_cast<uLong>(payload.size());
    auto written = static_cast<uLongf>(*size);
    std::vector<byte> out(static_cast<usize>(*size));
    const int result = ::uncompress2(reinterpret_cast<Bytef*>(out.data()), &written,
                                     reinterpret_cast<const Bytef*>(payload.data()), &consumed);
    if (result != Z_OK || written != out.size() || consumed != payload.size()) {
        return std::unexpected(ZstdError::CorruptFrame);
    }
    return out;
}

[[nodiscard]] Expected<std::vector<byte>, ZstdError> DecodeStream(ByteSpan input, usize max_output_bytes) {
    std::unique_ptr<ZSTD_DStream, decltype(&ZSTD_freeDStream)> dstream{ZSTD_createDStream(), &ZSTD_freeDStream};
    if (!dstream || ZSTD_isError(ZSTD_initDStream(dstream.get())) != 0) {
        return std::unexpected(ZstdError::InternalError);
    }

    const usize chunk_cap = std::min(ZSTD_DStreamOutSize(), std::max(usize{1}, max_output_bytes));
    std::vector<byte> scratch(chunk_cap);
    std::vector<byte> out;

    ZSTD_inBuffer in_buf{input.data(), input.size(), 0};
    for (;;) {
        ZSTD_outBuffer out_buf{scratch.data(), scratch.size(), 0};
        const usize ret = ZSTD_decompressStream(dstream.get(), &out_buf, &in_buf);
        if (ZSTD_isError(ret) != 0) {
            return std::unexpected(ZstdError::CorruptFrame);
        }
        if (out_buf.pos > max_output_bytes - out.size()) {
            return std::unexpected(ZstdError::OutputTooLarge);
        }
        out.insert(out.end(), scratch.begin(), scratch.begin() + static_cast<isize>(out_buf.pos));
        if (ret == 0 && in_buf.pos == in_buf.size) {
            return out;
        }
        if (in_buf.pos == in_buf.size && out_buf.pos < out_buf.size) {
            return std::unexpected(ZstdError::CorruptFrame);
        }
    }
}

} // namespace

Expected<std::vector<byte>, ZstdError> ZstdCompress(ByteSpan input, i32 level) {
    const usize bound = ZSTD_compressBound(input.size());
    if (ZSTD_isError(bound) != 0) {
        return std::unexpected(ZstdError::InternalError);
    }

    std::vector<byte> out(bound);
    ZSTD_CCtx* cctx = ThreadLocalCCtx();
    const usize written = cctx != nullptr
                              ? ZSTD_compressCCtx(cctx, out.data(), out.size(), input.data(), input.size(), level)
                              : ZSTD_compress(out.data(), out.size(), input.data(), input.size(), level);
    if (ZSTD_isError(written) != 0) {
        return std::unexpected(ZstdError::InternalError);
    }
    out.resize(written);
    return out;
}

Expected<std::vector<byte>, ZstdError> ZstdDecompress(ByteSpan input, usize max_output_bytes) {
    if (input.empty()) {
        return std::unexpected(ZstdError::InvalidInput);
    }

    const unsigned long long content_size = ZSTD_getFrameContentSize(input.data(), input.size());
    if (content_size == ZSTD_CONTENTSIZE_ERROR) {
        return std::unexpected(ZstdError::CorruptFrame);
    }

    if (content_size != ZSTD_CONTENTSIZE_UNKNOWN) {
        if (content_size > static_cast<unsigned long long>(max_output_bytes)) {
            return std::unexpected(ZstdError::OutputTooLarge);
        }
        std::vector<byte> out(static_cast<usize>(content_size));
        const usize written = ZSTD_decompress(out.data(), out.size(), input.data(), input.size());
        if (ZSTD_isError(written) != 0 || written != out.size()) {
            return std::unexpected(ZstdError::CorruptFrame);
        }
        return out;
    }

    return DecodeStream(input, max_output_bytes);
}

Expected<ByteSpan, ZstdError> DecodeStatePayload(ByteSpan input, std::vector<byte>& storage, usize limit) {
    const auto magic = core::ReadLe<core::u32>(input, 0u);
    if (magic != ZSTD_MAGICNUMBER && magic != kLegacyWebMagic) return input;
    auto bytes = magic == kLegacyWebMagic ? InflateLegacyState(input, limit) : ZstdDecompress(input, limit);
    if (!bytes) return std::unexpected(bytes.error());
    storage = std::move(*bytes);
    return ByteSpan{storage};
}

} // namespace io
