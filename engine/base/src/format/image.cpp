#include <engine/base/bytes.hpp>
#include <engine/base/format_adapters.hpp>

#include "codecs.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wconversion"
  #pragma GCC diagnostic ignored "-Wsign-conversion"
  #pragma GCC diagnostic ignored "-Wunused-function"
  #pragma GCC diagnostic ignored "-Wmissing-field-initializers"
  #pragma GCC diagnostic ignored "-Wunused-parameter"
#endif

// NOLINTBEGIN(bugprone-reserved-identifier)
#ifndef __clang_analyzer__
  #define WUFFS_IMPLEMENTATION
#endif
#define WUFFS_CONFIG__STATIC_FUNCTIONS
#define WUFFS_CONFIG__MODULES
#define WUFFS_CONFIG__MODULE__BASE
#define WUFFS_CONFIG__MODULE__ADLER32
#define WUFFS_CONFIG__MODULE__CRC32
#define WUFFS_CONFIG__MODULE__DEFLATE
#define WUFFS_CONFIG__MODULE__ZLIB
#define WUFFS_CONFIG__MODULE__LZW
#define WUFFS_CONFIG__MODULE__VP8
#define WUFFS_CONFIG__MODULE__PNG
#define WUFFS_CONFIG__MODULE__JPEG
#define WUFFS_CONFIG__MODULE__BMP
#define WUFFS_CONFIG__MODULE__GIF
#define WUFFS_CONFIG__MODULE__TARGA
#define WUFFS_CONFIG__MODULE__WEBP
#define WUFFS_CONFIG__MODULE__QOI
#include <wuffs-v0.4.c> // NOLINT(bugprone-suspicious-include)
// NOLINTEND(bugprone-reserved-identifier)

#ifndef __clang_analyzer__
  #define STB_IMAGE_IMPLEMENTATION
#endif
#define STBI_NO_STDIO
#define STBI_NO_PNG
#define STBI_NO_JPEG
#define STBI_NO_BMP
#define STBI_NO_GIF
#define STBI_NO_TGA
#include <stb_image.h>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic pop
#endif

namespace core::detail {

constexpr usize kMaxRetainedWuffsWorkbufBytes = usize{4} * 1024u * 1024u;

[[nodiscard]] bool has_png_signature(ByteSpan raw) noexcept {
    static constexpr u8 kPngSig[8] = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    return raw.size() >= sizeof(kPngSig) && std::memcmp(raw.data(), kPngSig, sizeof(kPngSig)) == 0;
}

namespace {

struct WuffsFreeDeleter {
    void operator()(void* p) const noexcept {
        // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,hicpp-no-malloc)
        std::free(p);
    }
};

template <class T> using WuffsUniquePtr = std::unique_ptr<T, WuffsFreeDeleter>;

struct ThreadWuffsScratch {
    WuffsUniquePtr<wuffs_png__decoder> png;
    WuffsUniquePtr<wuffs_jpeg__decoder> jpeg;
    WuffsUniquePtr<wuffs_bmp__decoder> bmp;
    WuffsUniquePtr<wuffs_gif__decoder> gif;
    WuffsUniquePtr<wuffs_targa__decoder> tga;
    WuffsUniquePtr<wuffs_webp__decoder> webp;
    WuffsUniquePtr<wuffs_qoi__decoder> qoi;
    std::vector<u8> workbuf;
};

struct WorkbufCapGuard {
    std::vector<u8>& buf;
    ~WorkbufCapGuard() {
        if (buf.capacity() > kMaxRetainedWuffsWorkbufBytes) {
            std::vector<u8>{}.swap(buf);
        }
    }
};

template <class Decoder, class AllocFn, class InitFn, class UpcastFn>
wuffs_base__image_decoder* ensure_wuffs_decoder(WuffsUniquePtr<Decoder>& slot, usize decoder_size, AllocFn alloc_fn,
                                                InitFn init_fn, UpcastFn upcast_fn, bool& recognized_by_wuffs) {
    recognized_by_wuffs = true;
    if (!slot) slot.reset(alloc_fn());
    if (!slot) return nullptr;
    const wuffs_base__status status = init_fn(slot.get(), decoder_size, WUFFS_VERSION, 0);
    return wuffs_base__status__is_ok(&status) ? upcast_fn(slot.get()) : nullptr;
}

wuffs_base__image_decoder* init_wuffs_decoder_for_fourcc(ThreadWuffsScratch& tls, i32 fourcc,
                                                         bool& recognized_by_wuffs) {
    switch (fourcc) {
    case WUFFS_BASE__FOURCC__PNG:
        return ensure_wuffs_decoder(tls.png, sizeof__wuffs_png__decoder(), wuffs_png__decoder__alloc,
                                    wuffs_png__decoder__initialize,
                                    wuffs_png__decoder__upcast_as__wuffs_base__image_decoder, recognized_by_wuffs);
    case WUFFS_BASE__FOURCC__JPEG:
        return ensure_wuffs_decoder(tls.jpeg, sizeof__wuffs_jpeg__decoder(), wuffs_jpeg__decoder__alloc,
                                    wuffs_jpeg__decoder__initialize,
                                    wuffs_jpeg__decoder__upcast_as__wuffs_base__image_decoder, recognized_by_wuffs);
    case WUFFS_BASE__FOURCC__BMP:
        return ensure_wuffs_decoder(tls.bmp, sizeof__wuffs_bmp__decoder(), wuffs_bmp__decoder__alloc,
                                    wuffs_bmp__decoder__initialize,
                                    wuffs_bmp__decoder__upcast_as__wuffs_base__image_decoder, recognized_by_wuffs);
    case WUFFS_BASE__FOURCC__GIF:
        return ensure_wuffs_decoder(tls.gif, sizeof__wuffs_gif__decoder(), wuffs_gif__decoder__alloc,
                                    wuffs_gif__decoder__initialize,
                                    wuffs_gif__decoder__upcast_as__wuffs_base__image_decoder, recognized_by_wuffs);
    case WUFFS_BASE__FOURCC__TGA:
        return ensure_wuffs_decoder(tls.tga, sizeof__wuffs_targa__decoder(), wuffs_targa__decoder__alloc,
                                    wuffs_targa__decoder__initialize,
                                    wuffs_targa__decoder__upcast_as__wuffs_base__image_decoder, recognized_by_wuffs);
    case WUFFS_BASE__FOURCC__WEBP:
        return ensure_wuffs_decoder(tls.webp, sizeof__wuffs_webp__decoder(), wuffs_webp__decoder__alloc,
                                    wuffs_webp__decoder__initialize,
                                    wuffs_webp__decoder__upcast_as__wuffs_base__image_decoder, recognized_by_wuffs);
    case WUFFS_BASE__FOURCC__QOI:
        return ensure_wuffs_decoder(tls.qoi, sizeof__wuffs_qoi__decoder(), wuffs_qoi__decoder__alloc,
                                    wuffs_qoi__decoder__initialize,
                                    wuffs_qoi__decoder__upcast_as__wuffs_base__image_decoder, recognized_by_wuffs);
    default:
        recognized_by_wuffs = false;
        return nullptr;
    }
}

Expected<std::shared_ptr<DecodedImage>, AssetError> decode_image_wuffs(ByteSpan raw, const ImageDecodeLimits& limits,
                                                                       bool& recognized_by_wuffs) {
    recognized_by_wuffs = false;
    auto* raw_ptr = const_cast<u8*>(reinterpret_cast<const u8*>(raw.data()));
    const i32 fourcc = wuffs_base__magic_number_guess_fourcc(wuffs_base__make_slice_u8(raw_ptr, raw.size()), true);

    thread_local ThreadWuffsScratch tls{};
    wuffs_base__image_decoder* dec = init_wuffs_decoder_for_fourcc(tls, fourcc, recognized_by_wuffs);
    if (dec == nullptr) return std::unexpected(AssetError::DecodeFailed);

    wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(raw_ptr, raw.size(), true);
    wuffs_base__image_config imgcfg{};
    wuffs_base__status status = wuffs_base__image_decoder__decode_image_config(dec, &imgcfg, &src);
    if (!wuffs_base__status__is_ok(&status)) return std::unexpected(AssetError::DecodeFailed);

    const u32 w = wuffs_base__pixel_config__width(&imgcfg.pixcfg);
    const u32 h = wuffs_base__pixel_config__height(&imgcfg.pixcfg);
    if (!image_dimensions_allowed(w, h, limits)) return std::unexpected(AssetError::DecodeFailed);

    wuffs_base__pixel_config dst_pixcfg{};
    wuffs_base__pixel_config__set(&dst_pixcfg, WUFFS_BASE__PIXEL_FORMAT__RGBA_NONPREMUL,
                                  WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, w, h);

    const wuffs_base__range_ii_u64 wb_range = wuffs_base__image_decoder__workbuf_len(dec);
    if (wuffs_base__range_ii_u64__is_empty(&wb_range) || wb_range.max_incl > limits.max_workbuf_bytes ||
        wb_range.max_incl > static_cast<u64>(std::numeric_limits<usize>::max())) {
        return std::unexpected(AssetError::DecodeFailed);
    }
    WorkbufCapGuard cap_guard{tls.workbuf};
    tls.workbuf.resize(static_cast<usize>(wb_range.max_incl));

    auto img = std::make_shared<DecodedImage>();
    img->width = w;
    img->height = h;
    img->channels = kRgbaChannels;
    img->rgba8.assign(static_cast<usize>(w) * static_cast<usize>(h) * kRgbaChannels, byte{0});

    wuffs_base__pixel_buffer pixbuf{};
    status = wuffs_base__pixel_buffer__set_from_slice(
        &pixbuf, &dst_pixcfg, wuffs_base__make_slice_u8(reinterpret_cast<u8*>(img->rgba8.data()), img->rgba8.size()));
    if (!wuffs_base__status__is_ok(&status)) return std::unexpected(AssetError::DecodeFailed);

    wuffs_base__frame_config frame_cfg{};
    status = wuffs_base__image_decoder__decode_frame_config(dec, &frame_cfg, &src);
    if (!wuffs_base__status__is_ok(&status)) return std::unexpected(AssetError::DecodeFailed);

    status = wuffs_base__image_decoder__decode_frame(dec, &pixbuf, &src, WUFFS_BASE__PIXEL_BLEND__SRC,
                                                     wuffs_base__make_slice_u8(tls.workbuf.data(), tls.workbuf.size()),
                                                     nullptr);
    if (!wuffs_base__status__is_ok(&status)) return std::unexpected(AssetError::DecodeFailed);

    return img;
}

Expected<std::shared_ptr<DecodedImage>, AssetError> decode_image_stb_fallback(ByteSpan raw,
                                                                              const ImageDecodeLimits& limits) {
    // Strictly guarded fallback for exotic formats Wuffs does not handle (e.g., PNM/PPM/PGM, PSD, HDR, PIC):
    // enforce INT_MAX length and stbi_info_from_memory dimension/pixel caps BEFORE stbi_load_from_memory.
    if (raw.size() > static_cast<usize>(std::numeric_limits<int>::max())) {
        return std::unexpected(AssetError::DecodeFailed);
    }
    const auto* raw_bytes = reinterpret_cast<const stbi_uc*>(raw.data());
    const auto raw_len = static_cast<int>(raw.size());

    int info_w = 0;
    int info_h = 0;
    int info_comp = 0;
    if (stbi_info_from_memory(raw_bytes, raw_len, &info_w, &info_h, &info_comp) == 0 || info_w <= 0 || info_h <= 0 ||
        !image_dimensions_allowed(static_cast<u64>(info_w), static_cast<u64>(info_h), limits)) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    int w = 0;
    int h = 0;
    int comp = 0;
    stbi_uc* pixels = stbi_load_from_memory(raw_bytes, raw_len, &w, &h, &comp, static_cast<int>(kRgbaChannels));
    if (pixels == nullptr || w <= 0 || h <= 0 ||
        !image_dimensions_allowed(static_cast<u64>(w), static_cast<u64>(h), limits)) {
        if (pixels != nullptr) stbi_image_free(pixels);
        return std::unexpected(AssetError::DecodeFailed);
    }

    auto img = std::make_shared<DecodedImage>();
    img->width = static_cast<u32>(w);
    img->height = static_cast<u32>(h);
    img->channels = kRgbaChannels;
    const usize byte_count = static_cast<usize>(w) * static_cast<usize>(h) * kRgbaChannels;
    img->rgba8.resize(byte_count);
    std::memcpy(img->rgba8.data(), pixels, byte_count);
    stbi_image_free(pixels);
    return img;
}

Expected<std::shared_ptr<DecodedImage>, AssetError> decode_image_rgba8(ByteSpan raw, const ImageDecodeLimits& limits) {
    if (raw.empty()) return std::unexpected(AssetError::DecodeFailed);

    bool recognized_by_wuffs = false;
    auto wuffs_img = decode_image_wuffs(raw, limits, recognized_by_wuffs);
    if (wuffs_img.has_value()) {
        return wuffs_img;
    }
    // Never fall through to stb_image when Wuffs recognized the format (PNG/JPEG/BMP/GIF/TGA/WebP/QOI)
    // and rejected an oversized, corrupt, or malicious image.
    if (recognized_by_wuffs || has_png_signature(raw)) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    return decode_image_stb_fallback(raw, limits);
}
} // namespace

Expected<AssetPayload, AssetError> decode_image_payload(StrID fmt, ByteSpan raw, const ImageDecodeLimits& limits) {
    auto img = decode_image_rgba8(raw, limits);
    if (!img.has_value()) {
        return std::unexpected(img.error());
    }
    AssetPayload out{};
    out.format = fmt;
    out.custom = std::move(*img);
    return out;
}

Expected<AssetPayload, AssetError> decode_png(ByteSpan raw) {
    return decode_image_payload(kFormatPng, raw, {});
}

} // namespace core::detail

namespace core {

Expected<DecodedImage, AssetError> decode_image(ByteSpan raw, const ImageDecodeLimits& limits) {
    auto payload = detail::decode_image_payload(kFormatImage, raw, limits);
    if (!payload.has_value()) return std::unexpected(payload.error());
    return *std::static_pointer_cast<const DecodedImage>(payload->custom);
}

} // namespace core
