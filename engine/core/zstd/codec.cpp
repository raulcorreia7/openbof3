#include <engine/core/vfs/async_vfs.hpp>

#include <algorithm>
#include <memory>
#include <vector>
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

    // Streaming decompression when frame content size is unknown.
    struct DStreamDeleter {
        void operator()(ZSTD_DStream* s) const noexcept {
            if (s != nullptr) ZSTD_freeDStream(s);
        }
    };
    std::unique_ptr<ZSTD_DStream, DStreamDeleter> dstream{ZSTD_createDStream()};
    if (!dstream) {
        return std::unexpected(ZstdError::InternalError);
    }
    if (ZSTD_isError(ZSTD_initDStream(dstream.get())) != 0) {
        return std::unexpected(ZstdError::InternalError);
    }

    const usize chunk_cap = std::min(ZSTD_DStreamOutSize(), std::max(usize{1}, max_output_bytes));
    std::vector<byte> scratch(chunk_cap);
    std::vector<byte> out;

    ZSTD_inBuffer in_buf{input.data(), input.size(), 0};
    while (in_buf.pos < in_buf.size) {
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
            break;
        }
    }

    return out;
}

} // namespace io
