#include <bof3/assets/codecs/adpcm.hpp>
#include <bof3/assets/codecs/mdec.hpp>
#include <bof3/assets/codecs/xa.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/import/importer_abi.h>
#include <contract/mount_provider.h>

#include <array>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace {

constexpr uint32_t kRgbaChannels = 4u;
constexpr uint32_t kAdpcmSampleRateHz = 44100u;
constexpr size_t kMdecDimHeaderBytes = 4u;
constexpr uint32_t kMdecMacroblockSize = 16u;
constexpr uint8_t kFiveBitMask = 0x1Fu;

struct DiscProviderContext {
    Bof3ImporterHandle* importer = nullptr;
};

void WritePsx15Rgba(uint16_t word, uint8_t* dst) noexcept {
    const uint8_t r5 = static_cast<uint8_t>(word & kFiveBitMask);
    const uint8_t g5 = static_cast<uint8_t>((word >> 5u) & kFiveBitMask);
    const uint8_t b5 = static_cast<uint8_t>((word >> 10u) & kFiveBitMask);
    dst[0] = static_cast<uint8_t>((r5 << 3u) | (r5 >> 2u));
    dst[1] = static_cast<uint8_t>((g5 << 3u) | (g5 >> 2u));
    dst[2] = static_cast<uint8_t>((b5 << 3u) | (b5 >> 2u));
    dst[3] = word == 0u ? 0u : 255u;
}

uint16_t LookupClutWord(const bof3::assets::formats::TimImage& tim, size_t idx) noexcept {
    if (!tim.clut.has_value() || idx >= tim.clut->words.size()) return 0u;
    return tim.clut->words[idx];
}

bool DecodeTimToRgba(const uint8_t* raw, size_t raw_len, SdkDecodedAsset* out_asset) {
    using bof3::assets::formats::TimMode;
    const auto tim = bof3::assets::formats::DecodeTim(std::as_bytes(std::span{raw, raw_len}));
    uint32_t width = 0u;
    if (tim.mode == TimMode::Indexed4) {
        width = static_cast<uint32_t>(tim.image.width) * 4u;
    } else if (tim.mode == TimMode::Indexed8) {
        width = static_cast<uint32_t>(tim.image.width) * 2u;
    } else if (tim.mode == TimMode::Direct15) {
        width = static_cast<uint32_t>(tim.image.width);
    } else if (tim.mode == TimMode::Direct24) {
        width = (static_cast<uint32_t>(tim.image.width) * 2u) / 3u;
    }
    const uint32_t height = static_cast<uint32_t>(tim.image.height);
    if (width == 0u || height == 0u) return false;
    const size_t total_bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * kRgbaChannels;
    auto* rgba = static_cast<uint8_t*>(std::malloc(total_bytes));
    if (rgba == nullptr) return false;

    size_t dst_off = 0u;
    if (tim.mode == TimMode::Indexed4) {
        for (const uint16_t word : tim.image.words) {
            for (uint32_t nib = 0u; nib < 4u; ++nib) {
                WritePsx15Rgba(LookupClutWord(tim, (word >> (nib * 4u)) & 0xFu), rgba + dst_off);
                dst_off += kRgbaChannels;
            }
        }
    } else if (tim.mode == TimMode::Indexed8) {
        for (const uint16_t word : tim.image.words) {
            WritePsx15Rgba(LookupClutWord(tim, word & 0xFFu), rgba + dst_off);
            dst_off += kRgbaChannels;
            WritePsx15Rgba(LookupClutWord(tim, (word >> 8u) & 0xFFu), rgba + dst_off);
            dst_off += kRgbaChannels;
        }
    } else if (tim.mode == TimMode::Direct15) {
        for (const uint16_t word : tim.image.words) {
            WritePsx15Rgba(word, rgba + dst_off);
            dst_off += kRgbaChannels;
        }
    } else {
        const auto bytes = std::as_bytes(std::span{tim.image.words});
        const size_t pixel_count = static_cast<size_t>(width) * static_cast<size_t>(height);
        for (size_t i = 0u; i < pixel_count && (i * 3u + 2u) < bytes.size(); ++i) {
            rgba[i * 4u + 0u] = static_cast<uint8_t>(bytes[i * 3u + 0u]);
            rgba[i * 4u + 1u] = static_cast<uint8_t>(bytes[i * 3u + 1u]);
            rgba[i * 4u + 2u] = static_cast<uint8_t>(bytes[i * 3u + 2u]);
            rgba[i * 4u + 3u] = 255u;
        }
    }
    out_asset->width = width;
    out_asset->height = height;
    out_asset->channels = kRgbaChannels;
    out_asset->sample_rate = 0u;
    out_asset->payload = rgba;
    out_asset->payload_size = total_bytes;
    return true;
}

bool DecodeAdpcmToPcm(const uint8_t* raw, size_t raw_len, SdkDecodedAsset* out_asset) {
    namespace adpcm = bof3::assets::codecs::adpcm;
    if (raw_len < adpcm::kBlockBytes || (raw_len % adpcm::kBlockBytes) != 0u) return false;
    const size_t block_count = raw_len / adpcm::kBlockBytes;
    const size_t total_samples = block_count * adpcm::kBlockSamples;
    const size_t total_bytes = total_samples * sizeof(int16_t);
    auto* pcm = static_cast<uint8_t*>(std::malloc(total_bytes));
    if (pcm == nullptr) return false;

    adpcm::PredictorState pred{};
    std::array<int16_t, adpcm::kBlockSamples> scratch{};
    const auto raw_bytes = std::as_bytes(std::span{raw, raw_len});
    for (size_t b = 0u; b < block_count; ++b) {
        adpcm::DecodeBlock(raw_bytes.subspan(b * adpcm::kBlockBytes, adpcm::kBlockBytes), pred, scratch);
        std::memcpy(pcm + b * adpcm::kBlockSamples * sizeof(int16_t), scratch.data(),
                    adpcm::kBlockSamples * sizeof(int16_t));
    }
    out_asset->width = 0u;
    out_asset->height = 0u;
    out_asset->channels = 1u;
    out_asset->sample_rate = kAdpcmSampleRateHz;
    out_asset->payload = pcm;
    out_asset->payload_size = total_bytes;
    return true;
}

bool DecodeXaToPcm(const uint8_t* raw, size_t raw_len, SdkDecodedAsset* out_asset) {
    namespace xa = bof3::assets::codecs::xa;
    if (raw_len < xa::kSectorBytes || (raw_len % xa::kSectorBytes) != 0u) return false;
    const size_t sector_count = raw_len / xa::kSectorBytes;
    const auto raw_bytes = std::as_bytes(std::span{raw, raw_len});
    const auto first_hdr = xa::ParseHeader(raw_bytes.subspan(0u, xa::kSectorBytes));
    if (!first_hdr.has_value() || !first_hdr->IsAudio()) return false;

    const size_t total_bytes = sector_count * xa::kMaxSectorSamples * sizeof(int16_t);
    auto* pcm = static_cast<uint8_t*>(std::malloc(total_bytes));
    if (pcm == nullptr) return false;

    xa::PredictorState pred{};
    std::array<int16_t, xa::kMaxSectorSamples> scratch{};
    size_t written_samples = 0u;
    for (size_t s = 0u; s < sector_count; ++s) {
        const auto decoded = xa::DecodeSector(raw_bytes.subspan(s * xa::kSectorBytes, xa::kSectorBytes), pred, scratch);
        if (!decoded.has_value()) {
            std::free(pcm);
            return false;
        }
        std::memcpy(pcm + written_samples * sizeof(int16_t), scratch.data(), *decoded * sizeof(int16_t));
        written_samples += *decoded;
    }
    out_asset->width = 0u;
    out_asset->height = 0u;
    out_asset->channels = first_hdr->IsStereo() ? 2u : 1u;
    out_asset->sample_rate = first_hdr->SampleRateHz();
    out_asset->payload = pcm;
    out_asset->payload_size = written_samples * sizeof(int16_t);
    return true;
}

bool DecodeMdecToRgba(const uint8_t* raw, size_t raw_len, SdkDecodedAsset* out_asset) {
    namespace mdec = bof3::assets::codecs::mdec;
    if (raw_len <= kMdecDimHeaderBytes) return false;
    const uint16_t width = static_cast<uint16_t>(raw[0] | (static_cast<uint16_t>(raw[1]) << 8u));
    const uint16_t height = static_cast<uint16_t>(raw[2] | (static_cast<uint16_t>(raw[3]) << 8u));
    if (width == 0u || height == 0u || (width % kMdecMacroblockSize) != 0u || (height % kMdecMacroblockSize) != 0u) {
        return false;
    }
    const size_t total_bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * kRgbaChannels;
    auto* rgba = static_cast<uint8_t*>(std::malloc(total_bytes));
    if (rgba == nullptr) return false;

    const auto bs = std::as_bytes(std::span{raw + kMdecDimHeaderBytes, raw_len - kMdecDimHeaderBytes});
    const auto out_span = std::as_writable_bytes(std::span{rgba, total_bytes});
    if (!mdec::DecodeFrame(bs, width, height, out_span).has_value()) {
        std::free(rgba);
        return false;
    }
    out_asset->width = width;
    out_asset->height = height;
    out_asset->channels = kRgbaChannels;
    out_asset->sample_rate = 0u;
    out_asset->payload = rgba;
    out_asset->payload_size = total_bytes;
    return true;
}

bool ProviderProbe(const char* source_path) {
    if (source_path == nullptr || source_path[0] == '\0') return false;
    std::error_code ec;
    const std::filesystem::path p(source_path);
    if (!std::filesystem::exists(p, ec)) return false;
    if (std::filesystem::is_directory(p, ec)) {
        return std::filesystem::exists(p / "BOF3", ec) || std::filesystem::exists(p / "bof3", ec) ||
               std::filesystem::exists(p / "SLUS_004.22", ec) || std::filesystem::exists(p / "SLPS_009.90", ec) ||
               std::filesystem::exists(p / "SLES_013.04", ec);
    }
    std::string ext = p.extension().string();
    for (char& ch : ext) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return ext == ".cue" || ext == ".bin" || ext == ".iso" || ext == ".img";
}

void* ProviderMount(const char* source_path, const void*) {
    if (source_path == nullptr || source_path[0] == '\0') return nullptr;
    char err[256]{};
    Bof3ImporterHandle* handle = bof3_importer_open(source_path, err, sizeof(err));
    if (handle == nullptr) return nullptr;
    auto* ctx = new (std::nothrow) DiscProviderContext{handle};
    if (ctx == nullptr) {
        bof3_importer_close(handle);
        return nullptr;
    }
    return ctx;
}

void ProviderUnmount(void* mount_ctx) {
    auto* ctx = static_cast<DiscProviderContext*>(mount_ctx);
    if (ctx == nullptr) return;
    if (ctx->importer != nullptr) {
        bof3_importer_close(ctx->importer);
        ctx->importer = nullptr;
    }
    delete ctx;
}

bool ProviderReadVirtual(void* mount_ctx, const char* virtual_path, size_t path_len, uint8_t** out_bytes,
                         size_t* out_len) {
    auto* ctx = static_cast<DiscProviderContext*>(mount_ctx);
    if (ctx == nullptr || ctx->importer == nullptr || virtual_path == nullptr || path_len == 0u ||
        out_bytes == nullptr || out_len == nullptr) {
        return false;
    }
    const std::string path_str(virtual_path, path_len);
    Bof3ImporterByteView view{};
    char err[256]{};
    if (!bof3_importer_read_chunk(ctx->importer, path_str.c_str(), &view, err, sizeof(err))) {
        return false;
    }
    uint8_t* copy = nullptr;
    if (view.size > 0u) {
        copy = static_cast<uint8_t*>(std::malloc(view.size));
        if (copy == nullptr) return false;
        std::memcpy(copy, view.data, view.size);
    }
    *out_bytes = copy;
    *out_len = view.size;
    return true;
}

bool ProviderExists(void* mount_ctx, const char* virtual_path, size_t path_len) {
    uint8_t* raw = nullptr;
    size_t len = 0u;
    if (!ProviderReadVirtual(mount_ctx, virtual_path, path_len, &raw, &len)) return false;
    std::free(raw);
    return true;
}

void ProviderFreeBytes(void*, uint8_t* bytes) {
    std::free(bytes);
}

bool ProviderDecodeAsset(void*, const char* format_id, const uint8_t* raw, size_t raw_len, SdkDecodedAsset* out_asset) {
    if (format_id == nullptr || raw == nullptr || raw_len == 0u || out_asset == nullptr) return false;
    *out_asset = SdkDecodedAsset{};
    out_asset->struct_size = sizeof(SdkDecodedAsset);
    out_asset->format_id = format_id;
    try {
        const std::string_view fmt{format_id};
        if (fmt == "tim") return DecodeTimToRgba(raw, raw_len, out_asset);
        if (fmt == "adpcm") return DecodeAdpcmToPcm(raw, raw_len, out_asset);
        if (fmt == "xa") return DecodeXaToPcm(raw, raw_len, out_asset);
        if (fmt == "mdec") return DecodeMdecToRgba(raw, raw_len, out_asset);
        return false;
    } catch (...) {
        std::free(out_asset->payload);
        out_asset->payload = nullptr;
        out_asset->payload_size = 0u;
        return false;
    }
}

void ProviderFreeDecodedAsset(void*, SdkDecodedAsset* asset) {
    if (asset == nullptr) return;
    std::free(asset->payload);
    asset->payload = nullptr;
    asset->payload_size = 0u;
}

constexpr SdkMountProviderApi kProviderApi{
    MOUNT_PROVIDER_ABI_VERSION,
    sizeof(SdkMountProviderApi),
    "bof3.disc",
    &ProviderProbe,
    &ProviderMount,
    &ProviderUnmount,
    &ProviderExists,
    &ProviderReadVirtual,
    &ProviderFreeBytes,
    &ProviderDecodeAsset,
    &ProviderFreeDecodedAsset,
};

} // namespace

extern "C" {
#if defined(_WIN32)
__declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((visibility("default")))
#endif
const SdkMountProviderApi* engine_get_mount_provider(void) {
    return &kProviderApi;
}
}
