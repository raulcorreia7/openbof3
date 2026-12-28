#pragma once

// Standard modder-first & 100% permissive FormatAdapters:
//   - Textures: PNG/JPEG/BMP/GIF/TGA/WebP/QOI (Wuffs memory-safe decoder) + guarded stb_image exotic fallback,
//               KTX2 (GPU-ready container + level index + RGBA8 decode)
//   - Video:    IMovieSource (WebM AV1+Opus via system dav1d + libopus; alongside adapter streams)
//   - Data:     TOML, JSON, CSV

#include <engine/core/asset_store.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>

#include <limits>
#include <memory>
#include <vector>

namespace core {

inline constexpr StrID kFormatPng = "png"_id;
inline constexpr StrID kFormatJpeg = "jpeg"_id;
inline constexpr StrID kFormatJpg = "jpg"_id;
inline constexpr StrID kFormatBmp = "bmp"_id;
inline constexpr StrID kFormatGif = "gif"_id;
inline constexpr StrID kFormatTga = "tga"_id;
inline constexpr StrID kFormatWebp = "webp"_id;
inline constexpr StrID kFormatQoi = "qoi"_id;
inline constexpr StrID kFormatImage = "image"_id;
inline constexpr StrID kFormatKtx2 = "ktx2"_id;
inline constexpr StrID kFormatWebm = "webm"_id;
inline constexpr StrID kFormatToml = "toml"_id;
inline constexpr StrID kFormatJson = "json"_id;
inline constexpr StrID kFormatCsv = "csv"_id;

inline constexpr u32 kDefaultMaxImageDimension = 16384u;
inline constexpr u64 kDefaultMaxImagePixels = u64{64} * 1024u * 1024u;
inline constexpr u64 kDefaultMaxImageWorkbufBytes = u64{64} * 1024u * 1024u;
inline constexpr u32 kRgbaChannels = 4u;

struct ImageDecodeLimits {
    u32 max_dimension = kDefaultMaxImageDimension;
    u64 max_pixels = kDefaultMaxImagePixels;
    u64 max_workbuf_bytes = kDefaultMaxImageWorkbufBytes;

    [[nodiscard]] static constexpr ImageDecodeLimits Unbounded() noexcept {
        return ImageDecodeLimits{
            .max_dimension = std::numeric_limits<u32>::max(),
            .max_pixels = std::numeric_limits<u64>::max(),
            .max_workbuf_bytes = std::numeric_limits<u64>::max(),
        };
    }
};

[[nodiscard]] constexpr bool ImageDimensionsAllowed(u64 w, u64 h, const ImageDecodeLimits& limits = {}) noexcept {
    if (w == 0u || h == 0u || w > limits.max_dimension || h > limits.max_dimension) return false;
    if (w > (limits.max_pixels / h)) return false;
    const u64 max_rgba_pixels = static_cast<u64>(std::numeric_limits<usize>::max()) / u64{kRgbaChannels};
    return w <= (max_rgba_pixels / h);
}

struct DecodedImage {
    u32 width = 0;
    u32 height = 0;
    u32 channels = kRgbaChannels;
    std::vector<byte> rgba8;
};

[[nodiscard]] Expected<DecodedImage, AssetError> DecodeImage(ByteSpan raw, const ImageDecodeLimits& limits = {});
[[nodiscard]] Expected<std::vector<byte>, Str> EncodePNG(u32 width, u32 height, ByteSpan rgba8);

struct DecodedKTX2Level {
    u64 byte_offset = 0;
    u64 byte_length = 0;
    u64 uncompressed_byte_length = 0;
};

struct DecodedKTX2Header {
    u32 vk_format = 0;
    u32 type_size = 0;
    u32 pixel_width = 0;
    u32 pixel_height = 0;
    u32 pixel_depth = 0;
    u32 layer_count = 0;
    u32 face_count = 0;
    u32 level_count = 0;
    u32 supercompression_scheme = 0;
    std::vector<DecodedKTX2Level> levels;
    // Populated for uncompressed R8/RG8/RGB8/BGR8/RGBA8/BGRA8 UNORM and SRGB level-0 textures
    // (VkFormat 9/15, 16/22, 23/29, 30/36, 37/43, 44/50), expanded to tightly packed RGBA8.
    std::vector<byte> rgba8_level0;
};

struct DecodedCSV {
    std::vector<std::vector<Str>> rows;
};

} // namespace core

namespace core {

// 100% permissive royalty-free movie codec hierarchy.
enum class MovieCodec : u8 {
    Av1Webm = 0,
    AdapterStream,
};

class IMovieSource {
public:
    virtual ~IMovieSource() = default;
    [[nodiscard]] virtual MovieCodec Codec() const noexcept = 0;
    [[nodiscard]] virtual u32 Width() const noexcept = 0;
    [[nodiscard]] virtual u32 Height() const noexcept = 0;
    [[nodiscard]] virtual f64 Framerate() const noexcept = 0;
    [[nodiscard]] virtual u32 AudioSampleRate() const noexcept { return 0u; }
    [[nodiscard]] virtual u32 AudioChannels() const noexcept { return 0u; }
    [[nodiscard]] virtual bool HasEnded() const noexcept = 0;
    [[nodiscard]] virtual bool DecodeNextFrameRgba(std::vector<byte>& out_rgba) = 0;
    [[nodiscard]] virtual bool DecodeNextAudioPcm(std::vector<f32>& out_interleaved) {
        out_interleaved.clear();
        return false;
    }
};

// Opens a movie container from a streaming ByteSource (zero full-file buffering) or in-memory bytes
// (WebM AV1+Opus backend hidden in video/webm.cpp).
[[nodiscard]] Expected<std::unique_ptr<IMovieSource>, AssetError>
OpenMovie(std::shared_ptr<const io::ByteSource> source);
[[nodiscard]] Expected<std::unique_ptr<IMovieSource>, AssetError> OpenMovie(ByteSpan bytes);
[[nodiscard]] Expected<std::unique_ptr<IMovieSource>, AssetError> OpenMovie(std::vector<byte> owned_bytes);
[[nodiscard]] inline Expected<std::unique_ptr<IMovieSource>, AssetError>
OpenWebmAv1Movie(std::shared_ptr<const io::ByteSource> source) {
    return OpenMovie(std::move(source));
}
[[nodiscard]] inline Expected<std::unique_ptr<IMovieSource>, AssetError> OpenWebmAv1Movie(ByteSpan bytes) {
    return OpenMovie(bytes);
}
[[nodiscard]] inline Expected<std::unique_ptr<IMovieSource>, AssetError>
OpenWebmAv1Movie(std::vector<byte> owned_bytes) {
    return OpenMovie(std::move(owned_bytes));
}

// Active link-time backend identifiers (for diagnostics and tests).
[[nodiscard]] cstr ImageDecoderBackendName() noexcept;
[[nodiscard]] cstr Ktx2DecoderBackendName() noexcept;

} // namespace core

namespace core {

// Registers all standard FormatAdapters (PNG/JPEG/BMP/GIF/TGA/WebP/QOI/image, KTX2, WebM/AV1+Opus, TOML, JSON, CSV).
void RegisterStandardFormatAdapters(FormatRegistry& registry);
void RegisterStandardFormatAdapters(AssetSystem& store);

// Off-thread Wuffs image texture decoder with a bounded O(1) LRU cache
// and in-flight request deduplication.
struct AsyncTextureCacheStats {
    usize cached_textures = 0;
    usize cached_bytes = 0;
    usize budget_bytes = 0;
    u64 cache_hits = 0;
    u64 cache_misses = 0;
    u64 evictions = 0;
    u64 completed_decodes = 0;
};

class AsyncTextureDecoder {
public:
    static constexpr usize kDefaultMaxEntries = 256u;
    static constexpr usize kDefaultMaxBytes = usize{16} * kBytesPerMiB;

    explicit AsyncTextureDecoder(JobSystem& jobs, usize max_entries = kDefaultMaxEntries,
                                 usize max_bytes = kDefaultMaxBytes);
    ~AsyncTextureDecoder();

    AsyncTextureDecoder(const AsyncTextureDecoder&) = delete;
    AsyncTextureDecoder& operator=(const AsyncTextureDecoder&) = delete;

    // Queues an off-thread PNG decode if not already cached or in flight.
    // Returns true if a new decode job was scheduled.
    bool PrefetchPng(StrID asset_id, std::vector<byte> encoded_png);

    // Non-blocking lookup; returns decoded image if resident in the bounded LRU cache.
    [[nodiscard]] std::shared_ptr<const DecodedImage> TryGet(StrID asset_id);

    // Waits until any in-flight decode for `asset_id` finishes (or returns cached entry immediately).
    [[nodiscard]] std::shared_ptr<const DecodedImage> WaitFor(StrID asset_id);

    // Invalidates a cached entry (e.g. on live-reload of a mod texture).
    bool Invalidate(StrID asset_id);

    void clear();
    void WaitAll();

    [[nodiscard]] AsyncTextureCacheStats Stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace core
