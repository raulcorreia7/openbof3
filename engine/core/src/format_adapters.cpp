#include <engine/core/format_adapters.hpp>

#include <cstdlib>
#include <cstring>
#include <memory>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif

#ifndef __clang_analyzer__
#define STB_IMAGE_IMPLEMENTATION
#endif
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include <stb_image.h>

#ifndef __clang_analyzer__
#define QOI_IMPLEMENTATION
#endif
#define QOI_NO_STDIO
#include <qoi.h>

#ifndef __clang_analyzer__
#define CGLTF_IMPLEMENTATION
#endif
#include <cgltf.h>

#ifndef __clang_analyzer__
#define PL_MPEG_IMPLEMENTATION
#endif
#include <pl_mpeg.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace engine::core {

namespace {

class Mpeg1MovieSource final : public IMovieSource {
public:
    explicit Mpeg1MovieSource(plm_t* plm) noexcept : plm_(plm) {
        if (plm_ != nullptr) {
            plm_set_audio_enabled(plm_, 0);
        }
    }

    ~Mpeg1MovieSource() override {
        if (plm_ != nullptr) {
            plm_destroy(plm_);
            plm_ = nullptr;
        }
    }

    [[nodiscard]] MovieCodec codec() const noexcept override { return MovieCodec::Mpeg1; }
    [[nodiscard]] u32 width() const noexcept override { return plm_ ? static_cast<u32>(plm_get_width(plm_)) : 0u; }
    [[nodiscard]] u32 height() const noexcept override { return plm_ ? static_cast<u32>(plm_get_height(plm_)) : 0u; }
    [[nodiscard]] f64 framerate() const noexcept override { return plm_ ? plm_get_framerate(plm_) : 0.0; }
    [[nodiscard]] bool has_ended() const noexcept override { return plm_ == nullptr || plm_has_ended(plm_) != 0; }

    [[nodiscard]] bool decode_next_frame_rgba(std::vector<byte>& out_rgba) override {
        if (plm_ == nullptr) return false;
        plm_frame_t* frame = plm_decode_video(plm_);
        if (frame == nullptr) return false;
        const auto w = static_cast<usize>(frame->width);
        const auto h = static_cast<usize>(frame->height);
        out_rgba.resize(w * h * 4u);
        plm_frame_to_rgba(frame, reinterpret_cast<uint8_t*>(out_rgba.data()), static_cast<int>(w * 4u));
        return true;
    }

private:
    plm_t* plm_ = nullptr;
};

Expected<AssetPayload, AssetError> decode_png(ByteSpan raw) {
    if (raw.empty()) return std::unexpected(AssetError::DecodeFailed);
    int w = 0;
    int h = 0;
    int comp = 0;
    stbi_uc* pixels = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(raw.data()), static_cast<int>(raw.size()),
                                            &w, &h, &comp, 4);
    if (pixels == nullptr || w <= 0 || h <= 0) {
        if (pixels != nullptr) stbi_image_free(pixels);
        return std::unexpected(AssetError::DecodeFailed);
    }

    auto img = std::make_shared<DecodedImage>();
    img->width = static_cast<u32>(w);
    img->height = static_cast<u32>(h);
    img->channels = 4;
    const usize byte_count = static_cast<usize>(w) * static_cast<usize>(h) * 4u;
    img->rgba8.resize(byte_count);
    std::memcpy(img->rgba8.data(), pixels, byte_count);
    stbi_image_free(pixels);

    AssetPayload out{};
    out.format = kFormatPng;
    out.custom = std::move(img);
    return out;
}

Expected<AssetPayload, AssetError> decode_qoi(ByteSpan raw) {
    if (raw.empty()) return std::unexpected(AssetError::DecodeFailed);
    qoi_desc desc{};
    void* pixels = qoi_decode(raw.data(), static_cast<int>(raw.size()), &desc, 4);
    if (pixels == nullptr || desc.width == 0 || desc.height == 0) {
        if (pixels != nullptr) std::free(pixels);
        return std::unexpected(AssetError::DecodeFailed);
    }

    auto img = std::make_shared<DecodedImage>();
    img->width = desc.width;
    img->height = desc.height;
    img->channels = 4;
    const usize byte_count = static_cast<usize>(desc.width) * static_cast<usize>(desc.height) * 4u;
    img->rgba8.resize(byte_count);
    std::memcpy(img->rgba8.data(), pixels, byte_count);
    std::free(pixels);

    AssetPayload out{};
    out.format = kFormatQoi;
    out.custom = std::move(img);
    return out;
}

Expected<AssetPayload, AssetError> decode_ktx2(ByteSpan raw) {
    static constexpr u8 kKtx2Magic[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
    if (raw.size() < 80u || std::memcmp(raw.data(), kKtx2Magic, 12) != 0) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    auto hdr = std::make_shared<DecodedKtx2Header>();
    auto read_u32 = [&](usize off) -> u32 {
        u32 v = 0;
        std::memcpy(&v, raw.data() + off, sizeof(u32));
        return v;
    };
    hdr->vk_format = read_u32(12);
    hdr->pixel_width = read_u32(20);
    hdr->pixel_height = read_u32(24);
    hdr->level_count = read_u32(40);

    AssetPayload out{};
    out.format = kFormatKtx2;
    out.bytes.assign(raw.begin(), raw.end());
    out.custom = std::move(hdr);
    return out;
}

Expected<AssetPayload, AssetError> decode_gltf(ByteSpan raw) {
    if (raw.empty()) return std::unexpected(AssetError::DecodeFailed);
    cgltf_options options{};
    cgltf_data* data = nullptr;
    const cgltf_result rc = cgltf_parse(&options, raw.data(), raw.size(), &data);
    if (rc != cgltf_result_success || data == nullptr) {
        if (data != nullptr) cgltf_free(data);
        return std::unexpected(AssetError::DecodeFailed);
    }

    auto summary = std::make_shared<DecodedModelSummary>();
    summary->mesh_count = data->meshes_count;
    summary->node_count = data->nodes_count;
    summary->material_count = data->materials_count;
    cgltf_free(data);

    AssetPayload out{};
    out.format = kFormatGltf;
    out.custom = std::move(summary);
    return out;
}

Expected<AssetPayload, AssetError> decode_csv(ByteSpan raw) {
    auto csv = std::make_shared<DecodedCsv>();
    const StrView text{reinterpret_cast<const char*>(raw.data()), raw.size()};
    std::vector<Str> row;
    Str cell;
    for (char ch : text) {
        if (ch == '\r') continue;
        if (ch == ',') {
            row.push_back(std::move(cell));
            cell.clear();
        } else if (ch == '\n') {
            row.push_back(std::move(cell));
            cell.clear();
            if (!row.empty()) csv->rows.push_back(std::move(row));
            row.clear();
        } else {
            cell.push_back(ch);
        }
    }
    if (!cell.empty() || !row.empty()) {
        row.push_back(std::move(cell));
        csv->rows.push_back(std::move(row));
    }

    AssetPayload out{};
    out.format = kFormatCsv;
    out.custom = std::move(csv);
    return out;
}

Expected<AssetPayload, AssetError> decode_text_passthrough(StrId fmt, ByteSpan raw) {
    AssetPayload out{};
    out.format = fmt;
    out.bytes.assign(raw.begin(), raw.end());
    out.text.resize(raw.size());
    if (!raw.empty()) std::memcpy(out.text.data(), raw.data(), raw.size());
    return out;
}

} // namespace

Expected<std::unique_ptr<IMovieSource>, AssetError> open_mpeg1_movie(ByteSpan bytes) {
    if (bytes.empty()) return std::unexpected(AssetError::DecodeFailed);
    plm_t* plm =
        plm_create_with_memory(const_cast<uint8_t*>(reinterpret_cast<const uint8_t*>(bytes.data())), bytes.size(), 0);
    if (plm == nullptr || plm_has_headers(plm) == 0) {
        if (plm != nullptr) plm_destroy(plm);
        return std::unexpected(AssetError::DecodeFailed);
    }
    return std::make_unique<Mpeg1MovieSource>(plm);
}

void register_standard_format_adapters(FormatAdapterRegistry& registry) {
    registry.register_adapter(kFormatPng, &decode_png);
    registry.register_adapter(kFormatQoi, &decode_qoi);
    registry.register_adapter(kFormatKtx2, &decode_ktx2);
    registry.register_adapter(kFormatGltf, &decode_gltf);
    registry.register_adapter(kFormatMpeg1, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        auto mv = open_mpeg1_movie(raw);
        if (!mv) return std::unexpected(mv.error());
        AssetPayload out{};
        out.format = kFormatMpeg1;
        out.bytes.assign(raw.begin(), raw.end());
        return out;
    });
    registry.register_adapter(kFormatToml, [](ByteSpan raw) { return decode_text_passthrough(kFormatToml, raw); });
    registry.register_adapter(kFormatJson, [](ByteSpan raw) { return decode_text_passthrough(kFormatJson, raw); });
    registry.register_adapter(kFormatCsv, &decode_csv);
}

void register_standard_format_adapters(AssetStore& store) {
    store.register_adapter(kFormatPng, &decode_png);
    store.register_adapter(kFormatQoi, &decode_qoi);
    store.register_adapter(kFormatKtx2, &decode_ktx2);
    store.register_adapter(kFormatGltf, &decode_gltf);
    store.register_adapter(kFormatMpeg1, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        auto mv = open_mpeg1_movie(raw);
        if (!mv) return std::unexpected(mv.error());
        AssetPayload out{};
        out.format = kFormatMpeg1;
        out.bytes.assign(raw.begin(), raw.end());
        return out;
    });
    store.register_adapter(kFormatToml, [](ByteSpan raw) { return decode_text_passthrough(kFormatToml, raw); });
    store.register_adapter(kFormatJson, [](ByteSpan raw) { return decode_text_passthrough(kFormatJson, raw); });
    store.register_adapter(kFormatCsv, &decode_csv);
}

} // namespace engine::core
