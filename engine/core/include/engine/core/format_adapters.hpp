#pragma once

// Standard modder-first & potato-fast FormatAdapters:
//   - Textures: PNG (stb_image), QOI (qoi.h), KTX2
//   - Models:   glTF 2.0 (.glb / .gltf via cgltf)
//   - Video:    IMovieSource (Primary: MPEG-1 via pl_mpeg; Optional: VP9/WebM seam)
//   - Data:     TOML, JSON, CSV

#include <engine/core/asset_store.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <memory>
#include <vector>

namespace engine::core {

inline constexpr StrId kFormatPng = "png"_id;
inline constexpr StrId kFormatQoi = "qoi"_id;
inline constexpr StrId kFormatKtx2 = "ktx2"_id;
inline constexpr StrId kFormatGltf = "gltf"_id;
inline constexpr StrId kFormatMpeg1 = "mpg"_id;
inline constexpr StrId kFormatToml = "toml"_id;
inline constexpr StrId kFormatJson = "json"_id;
inline constexpr StrId kFormatCsv = "csv"_id;

struct DecodedImage {
    u32 width = 0;
    u32 height = 0;
    u32 channels = 4;
    std::vector<byte> rgba8;
};

struct DecodedKtx2Header {
    u32 vk_format = 0;
    u32 pixel_width = 0;
    u32 pixel_height = 0;
    u32 level_count = 0;
};

struct DecodedModelSummary {
    usize mesh_count = 0;
    usize node_count = 0;
    usize material_count = 0;
};

struct DecodedCsv {
    std::vector<std::vector<Str>> rows;
};

// 2-tier royalty-free movie codec hierarchy (Primary: MPEG-1 via pl_mpeg; Optional: VP9/WebM).
enum class MovieCodec : u8 {
    Mpeg1 = 0,
    Vp9Webm,
};

class IMovieSource {
public:
    virtual ~IMovieSource() = default;
    [[nodiscard]] virtual MovieCodec codec() const noexcept = 0;
    [[nodiscard]] virtual u32 width() const noexcept = 0;
    [[nodiscard]] virtual u32 height() const noexcept = 0;
    [[nodiscard]] virtual f64 framerate() const noexcept = 0;
    [[nodiscard]] virtual bool has_ended() const noexcept = 0;
    [[nodiscard]] virtual bool decode_next_frame_rgba(std::vector<byte>& out_rgba) = 0;
};

// Creates a built-in MPEG-1 (pl_mpeg) streaming movie source from in-memory bytes.
[[nodiscard]] Expected<std::unique_ptr<IMovieSource>, AssetError> open_mpeg1_movie(ByteSpan bytes);

// Registers all standard modder-first FormatAdapters (PNG, QOI, KTX2, glTF, MPEG-1, TOML, JSON, CSV).
void register_standard_format_adapters(FormatAdapterRegistry& registry);
void register_standard_format_adapters(AssetStore& store);

} // namespace engine::core
