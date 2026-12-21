#pragma once

// Standard modder-first & 100% permissive FormatAdapters:
//   - Textures: PNG/JPEG/BMP/GIF/TGA/WebP/QOI (Wuffs memory-safe decoder) + guarded stb_image exotic fallback,
//               KTX2 (GPU-ready container + level index + RGBA8 decode)
//   - Models:   glTF 2.0 (.glb / .gltf via cgltf)
//   - Video:    IMovieSource (WebM AV1+Opus via system dav1d + libopus; alongside adapter streams)
//   - Data:     TOML, JSON, CSV, Markdown (CommonMark/GFM via md4c)

#include <engine/core/asset_store.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <functional>
#include <memory>
#include <vector>

namespace engine::core {

inline constexpr StrId kFormatPng = "png"_id;
inline constexpr StrId kFormatJpeg = "jpeg"_id;
inline constexpr StrId kFormatJpg = "jpg"_id;
inline constexpr StrId kFormatBmp = "bmp"_id;
inline constexpr StrId kFormatGif = "gif"_id;
inline constexpr StrId kFormatTga = "tga"_id;
inline constexpr StrId kFormatWebp = "webp"_id;
inline constexpr StrId kFormatQoi = "qoi"_id;
inline constexpr StrId kFormatImage = "image"_id;
inline constexpr StrId kFormatKtx2 = "ktx2"_id;
inline constexpr StrId kFormatGltf = "gltf"_id;
inline constexpr StrId kFormatWebm = "webm"_id;
inline constexpr StrId kFormatToml = "toml"_id;
inline constexpr StrId kFormatJson = "json"_id;
inline constexpr StrId kFormatCsv = "csv"_id;
inline constexpr StrId kFormatMd = "md"_id;
inline constexpr StrId kFormatMarkdown = "markdown"_id;

struct DecodedImage {
    u32 width = 0;
    u32 height = 0;
    u32 channels = 4;
    std::vector<byte> rgba8;
};

struct DecodedKtx2Level {
    u64 byte_offset = 0;
    u64 byte_length = 0;
    u64 uncompressed_byte_length = 0;
};

struct DecodedKtx2Header {
    u32 vk_format = 0;
    u32 type_size = 0;
    u32 pixel_width = 0;
    u32 pixel_height = 0;
    u32 pixel_depth = 0;
    u32 layer_count = 0;
    u32 face_count = 0;
    u32 level_count = 0;
    u32 supercompression_scheme = 0;
    std::vector<DecodedKtx2Level> levels;
    // Populated for uncompressed R8/RG8/RGB8/BGR8/RGBA8/BGRA8 UNORM and SRGB level-0 textures
    // (VkFormat 9/15, 16/22, 23/29, 30/36, 37/43, 44/50), expanded to tightly packed RGBA8.
    std::vector<byte> rgba8_level0;
};

struct DecodedModelSummary {
    usize mesh_count = 0;
    usize node_count = 0;
    usize material_count = 0;
};

struct GltfMaterialTextures {
    Opt<usize> base_color;
    Opt<usize> metallic_roughness;
    Opt<usize> normal;
    Opt<usize> occlusion;
    Opt<usize> emissive;
};

struct DecodedGltfTextures {
    // Material slots index textures in document order. KTX2 payloads retain GPU formats.
    std::vector<std::shared_ptr<const AssetPayload>> textures;
    std::vector<GltfMaterialTextures> materials;
};

// The caller resolves normalized, model-relative paths against its current asset generation.
using GltfRead = std::function<Expected<std::vector<byte>, AssetError>(StrView)>;
[[nodiscard]] Expected<DecodedGltfTextures, AssetError> decode_gltf_textures(ByteSpan raw, const GltfRead& read = {});

struct DecodedCsv {
    std::vector<std::vector<Str>> rows;
};

enum class MarkdownFlavor : u8 {
    CommonMark = 0,
    GitHub,
};

struct MarkdownOptions {
    MarkdownFlavor flavor = MarkdownFlavor::CommonMark;
    usize max_input_bytes = usize{4} * 1024 * 1024;
    usize max_output_bytes = usize{16} * 1024 * 1024;
    usize max_blocks = 65536;
    usize max_spans = 65536;
    usize max_nesting = 64;
};

struct MarkdownHeading {
    u8 level = 0;
    Str text;
};

struct MarkdownLink {
    Str text;
    Str url;
    Str title;
};

struct MarkdownDocument {
    // Sanitized HTML fragment. Raw HTML is escaped, URLs are restricted to safe schemes,
    // and every text/attribute byte is HTML-escaped.
    Str html;
    // Text-only rendering with block separation and decoded entities/escapes.
    Str text;
    std::vector<MarkdownHeading> headings;
    std::vector<MarkdownLink> links;
    std::vector<MarkdownLink> images;
};

// Validates UTF-8, parses CommonMark/GFM via md4c, and enforces the supplied limits.
[[nodiscard]] Expected<MarkdownDocument, AssetError> parse_markdown(ByteSpan utf8, const MarkdownOptions& options = {});

} // namespace engine::core

namespace engine::media {

using namespace engine::types;
using engine::core::AssetError;

// 100% permissive royalty-free movie codec hierarchy.
enum class MovieCodec : u8 {
    Av1Webm = 0,
    AdapterStream,
};

class IMovieSource {
public:
    virtual ~IMovieSource() = default;
    [[nodiscard]] virtual MovieCodec codec() const noexcept = 0;
    [[nodiscard]] virtual u32 width() const noexcept = 0;
    [[nodiscard]] virtual u32 height() const noexcept = 0;
    [[nodiscard]] virtual f64 framerate() const noexcept = 0;
    [[nodiscard]] virtual u32 audio_sample_rate() const noexcept { return 0u; }
    [[nodiscard]] virtual u32 audio_channels() const noexcept { return 0u; }
    [[nodiscard]] virtual bool has_ended() const noexcept = 0;
    [[nodiscard]] virtual bool decode_next_frame_rgba(std::vector<byte>& out_rgba) = 0;
    [[nodiscard]] virtual bool decode_next_audio_pcm(std::vector<f32>& out_interleaved) {
        out_interleaved.clear();
        return false;
    }
};

// Opens a movie container from in-memory bytes (WebM AV1+Opus backend hidden in format_adapters.cpp).
// Prefer the std::vector<byte> overload to avoid copying the container buffer.
[[nodiscard]] Expected<std::unique_ptr<IMovieSource>, AssetError> open_movie(ByteSpan bytes);
[[nodiscard]] Expected<std::unique_ptr<IMovieSource>, AssetError> open_movie(std::vector<byte> owned_bytes);
[[nodiscard]] inline Expected<std::unique_ptr<IMovieSource>, AssetError> open_webm_av1_movie(ByteSpan bytes) {
    return open_movie(bytes);
}
[[nodiscard]] inline Expected<std::unique_ptr<IMovieSource>, AssetError>
open_webm_av1_movie(std::vector<byte> owned_bytes) {
    return open_movie(std::move(owned_bytes));
}

// Active link-time backend identifiers (for diagnostics and tests).
[[nodiscard]] cstr image_decoder_backend_name() noexcept;
[[nodiscard]] cstr mesh_decoder_backend_name() noexcept;
[[nodiscard]] cstr ktx2_decoder_backend_name() noexcept;

} // namespace engine::media

namespace engine::core {

using engine::media::IMovieSource;
using engine::media::MovieCodec;
using engine::media::open_movie;
using engine::media::open_webm_av1_movie;

// Registers all standard modder-first FormatAdapters (PNG/JPEG/BMP/GIF/TGA/WebP/QOI/image, KTX2, glTF, WebM/AV1+Opus,
// TOML, JSON, CSV, Markdown).
void register_standard_format_adapters(FormatAdapterRegistry& registry);
void register_standard_format_adapters(AssetStore& store);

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
    explicit AsyncTextureDecoder(JobSystem& jobs, usize max_entries = 256u, usize max_bytes = usize{16} * 1024 * 1024);
    ~AsyncTextureDecoder();

    AsyncTextureDecoder(const AsyncTextureDecoder&) = delete;
    AsyncTextureDecoder& operator=(const AsyncTextureDecoder&) = delete;

    // Queues an off-thread PNG decode if not already cached or in flight.
    // Returns true if a new decode job was scheduled.
    bool prefetch_png(StrId asset_id, std::vector<byte> encoded_png);

    // Non-blocking lookup; returns decoded image if resident in the bounded LRU cache.
    [[nodiscard]] std::shared_ptr<const DecodedImage> try_get(StrId asset_id);

    // Waits until any in-flight decode for `asset_id` finishes (or returns cached entry immediately).
    [[nodiscard]] std::shared_ptr<const DecodedImage> wait_for(StrId asset_id);

    // Invalidates a cached entry (e.g. on live-reload of a mod texture).
    bool invalidate(StrId asset_id);

    void clear();
    void wait_all();

    [[nodiscard]] AsyncTextureCacheStats stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace engine::core
