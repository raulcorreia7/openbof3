#include <bof3/assets/codecs/adpcm.hpp>
#include <bof3/assets/codecs/mdec.hpp>
#include <bof3/assets/codecs/xa.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/import/importer_abi.h>
#include <engine/core/scalars.hpp>

#include "catalog.hpp"

#include <array>
#include <contract/mount_provider.h>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace {

using core::i16;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

constexpr u32 kRgbaChannels = 4u;
constexpr u32 kRgbChannels = 3u;
constexpr u32 kAdpcmSampleRateHz = 44100u;
constexpr usize kMdecDimHeaderBytes = 4u;
constexpr u32 kMdecMacroblockSize = 16u;
constexpr u8 kFiveBitMask = 0x1Fu;
constexpr u32 kPsx5To8Shift = 3u;
constexpr u32 kPsxGreenShift = 5u;
constexpr u32 kPsxBlueShift = 10u;
constexpr u8 kAlphaOpaque = 255u;
constexpr u32 kNibblesPerWord = 4u;
constexpr u32 kBitsPerNibble = 4u;
constexpr u32 kNibbleMask = 0xFu;
constexpr u32 kBitsPerByte = 8u;
constexpr u32 kByteMask = 0xFFu;
constexpr usize kAlphaChannelIndex = 3u;
constexpr usize kErrorBufferSize = 256u;

struct DiscProviderContext {
    Bof3ImporterHandle* importer = nullptr;
};

void WritePsx15Rgba(u16 word, u8* dst) noexcept {
    const auto r5 = static_cast<u8>(word & kFiveBitMask);
    const auto g5 = static_cast<u8>((word >> kPsxGreenShift) & kFiveBitMask);
    const auto b5 = static_cast<u8>((word >> kPsxBlueShift) & kFiveBitMask);
    dst[0] = static_cast<u8>((r5 << kPsx5To8Shift) | (r5 >> 2u));
    dst[1] = static_cast<u8>((g5 << kPsx5To8Shift) | (g5 >> 2u));
    dst[2] = static_cast<u8>((b5 << kPsx5To8Shift) | (b5 >> 2u));
    dst[kAlphaChannelIndex] = word == 0u ? 0u : kAlphaOpaque;
}

u16 LookupClutWord(const bof3::assets::formats::TimImage& tim, usize idx) noexcept {
    if (!tim.clut.has_value() || idx >= tim.clut->words.size()) return 0u;
    return tim.clut->words[idx];
}

bool DecodeTimToRgba(const u8* raw, usize raw_len, SdkDecodedAsset* out_asset) {
    using bof3::assets::formats::TimMode;
    const auto tim = bof3::assets::formats::DecodeTim(std::as_bytes(std::span{raw, raw_len}));
    u32 width = 0u;
    if (tim.mode == TimMode::Indexed4) {
        width = static_cast<u32>(tim.image.width) * kNibblesPerWord;
    } else if (tim.mode == TimMode::Indexed8) {
        width = static_cast<u32>(tim.image.width) * 2u;
    } else if (tim.mode == TimMode::Direct15) {
        width = static_cast<u32>(tim.image.width);
    } else if (tim.mode == TimMode::Direct24) {
        width = (static_cast<u32>(tim.image.width) * 2u) / kRgbChannels;
    }
    const auto height = static_cast<u32>(tim.image.height);
    if (width == 0u || height == 0u) return false;
    const usize total_bytes = static_cast<usize>(width) * static_cast<usize>(height) * kRgbaChannels;
    auto* rgba = static_cast<u8*>(std::malloc(total_bytes));
    if (rgba == nullptr) return false;

    usize dst_off = 0u;
    if (tim.mode == TimMode::Indexed4) {
        for (const u16 word : tim.image.words) {
            for (u32 nib = 0u; nib < kNibblesPerWord; ++nib) {
                WritePsx15Rgba(LookupClutWord(tim, (word >> (nib * kBitsPerNibble)) & kNibbleMask), rgba + dst_off);
                dst_off += kRgbaChannels;
            }
        }
    } else if (tim.mode == TimMode::Indexed8) {
        for (const u16 word : tim.image.words) {
            WritePsx15Rgba(LookupClutWord(tim, word & kByteMask), rgba + dst_off);
            dst_off += kRgbaChannels;
            WritePsx15Rgba(LookupClutWord(tim, (word >> kBitsPerByte) & kByteMask), rgba + dst_off);
            dst_off += kRgbaChannels;
        }
    } else if (tim.mode == TimMode::Direct15) {
        for (const u16 word : tim.image.words) {
            WritePsx15Rgba(word, rgba + dst_off);
            dst_off += kRgbaChannels;
        }
    } else {
        const auto bytes = std::as_bytes(std::span{tim.image.words});
        const usize pixel_count = static_cast<usize>(width) * static_cast<usize>(height);
        for (usize i = 0u; i < pixel_count && (i * kRgbChannels + 2u) < bytes.size(); ++i) {
            rgba[i * kRgbaChannels + 0u] = static_cast<u8>(bytes[i * kRgbChannels + 0u]);
            rgba[i * kRgbaChannels + 1u] = static_cast<u8>(bytes[i * kRgbChannels + 1u]);
            rgba[i * kRgbaChannels + 2u] = static_cast<u8>(bytes[i * kRgbChannels + 2u]);
            rgba[i * kRgbaChannels + kAlphaChannelIndex] = kAlphaOpaque;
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

bool DecodeAdpcmToPcm(const u8* raw, usize raw_len, SdkDecodedAsset* out_asset) {
    namespace adpcm = bof3::assets::codecs::adpcm;
    if (raw_len < adpcm::kBlockBytes || (raw_len % adpcm::kBlockBytes) != 0u) return false;
    const usize block_count = raw_len / adpcm::kBlockBytes;
    const usize total_samples = block_count * adpcm::kBlockSamples;
    const usize total_bytes = total_samples * sizeof(i16);
    auto* pcm = static_cast<u8*>(std::malloc(total_bytes));
    if (pcm == nullptr) return false;

    adpcm::PredictorState pred{};
    std::array<i16, adpcm::kBlockSamples> scratch{};
    const auto raw_bytes = std::as_bytes(std::span{raw, raw_len});
    for (usize b = 0u; b < block_count; ++b) {
        adpcm::DecodeBlock(raw_bytes.subspan(b * adpcm::kBlockBytes, adpcm::kBlockBytes), pred, scratch);
        std::memcpy(pcm + b * adpcm::kBlockSamples * sizeof(i16), scratch.data(), adpcm::kBlockSamples * sizeof(i16));
    }
    out_asset->width = 0u;
    out_asset->height = 0u;
    out_asset->channels = 1u;
    out_asset->sample_rate = kAdpcmSampleRateHz;
    out_asset->payload = pcm;
    out_asset->payload_size = total_bytes;
    return true;
}

bool DecodeXaToPcm(const u8* raw, usize raw_len, SdkDecodedAsset* out_asset) {
    namespace xa = bof3::assets::codecs::xa;
    if (raw_len < xa::kSectorBytes || (raw_len % xa::kSectorBytes) != 0u) return false;
    const usize sector_count = raw_len / xa::kSectorBytes;
    const auto raw_bytes = std::as_bytes(std::span{raw, raw_len});
    const auto first_hdr = xa::ParseHeader(raw_bytes.subspan(0u, xa::kSectorBytes));
    if (!first_hdr.has_value() || !first_hdr->IsAudio()) return false;

    const usize total_bytes = sector_count * xa::kMaxSectorSamples * sizeof(i16);
    auto* pcm = static_cast<u8*>(std::malloc(total_bytes));
    if (pcm == nullptr) return false;

    xa::PredictorState pred{};
    std::array<i16, xa::kMaxSectorSamples> scratch{};
    usize written_samples = 0u;
    for (usize s = 0u; s < sector_count; ++s) {
        const auto decoded = xa::DecodeSector(raw_bytes.subspan(s * xa::kSectorBytes, xa::kSectorBytes), pred, scratch);
        if (!decoded.has_value()) {
            std::free(pcm);
            return false;
        }
        std::memcpy(pcm + written_samples * sizeof(i16), scratch.data(), *decoded * sizeof(i16));
        written_samples += *decoded;
    }
    out_asset->width = 0u;
    out_asset->height = 0u;
    out_asset->channels = first_hdr->IsStereo() ? 2u : 1u;
    out_asset->sample_rate = first_hdr->SampleRateHz();
    out_asset->payload = pcm;
    out_asset->payload_size = written_samples * sizeof(i16);
    return true;
}

bool DecodeMdecToRgba(const u8* raw, usize raw_len, SdkDecodedAsset* out_asset) {
    namespace mdec = bof3::assets::codecs::mdec;
    if (raw_len <= kMdecDimHeaderBytes) return false;
    const u16 width = static_cast<u16>(raw[0] | (static_cast<u16>(raw[1]) << 8u));
    const u16 height = static_cast<u16>(raw[2] | (static_cast<u16>(raw[3]) << 8u));
    if (width == 0u || height == 0u || (width % kMdecMacroblockSize) != 0u || (height % kMdecMacroblockSize) != 0u) {
        return false;
    }
    const usize total_bytes = static_cast<usize>(width) * static_cast<usize>(height) * kRgbaChannels;
    auto* rgba = static_cast<u8*>(std::malloc(total_bytes));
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
    char err[kErrorBufferSize]{};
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

bool ProviderReadVirtual(void* mount_ctx, const char* virtual_path, usize path_len, u8** out_bytes, usize* out_len) {
    auto* ctx = static_cast<DiscProviderContext*>(mount_ctx);
    if (ctx == nullptr || ctx->importer == nullptr || virtual_path == nullptr || path_len == 0u ||
        out_bytes == nullptr || out_len == nullptr) {
        return false;
    }
    const std::string path_str(virtual_path, path_len);
    Bof3ImporterByteView view{};
    char err[kErrorBufferSize]{};
    if (!bof3_importer_read_chunk(ctx->importer, path_str.c_str(), &view, err, sizeof(err))) {
        return false;
    }
    u8* copy = nullptr;
    if (view.size > 0u) {
        copy = static_cast<u8*>(std::malloc(view.size));
        if (copy == nullptr) return false;
        std::memcpy(copy, view.data, view.size);
    }
    *out_bytes = copy;
    *out_len = view.size;
    return true;
}

bool ProviderExists(void* mount_ctx, const char* virtual_path, usize path_len) {
    auto* ctx = static_cast<DiscProviderContext*>(mount_ctx);
    if (ctx == nullptr || ctx->importer == nullptr || virtual_path == nullptr || path_len == 0u) return false;
    return bof3::assets::import::ImporterChunkExists(ctx->importer, std::string_view{virtual_path, path_len});
}

bool ProviderStatVirtual(void* mount_ctx, const char* virtual_path, usize path_len, u64* out_size) {
    if (out_size != nullptr) *out_size = 0u;
    auto* ctx = static_cast<DiscProviderContext*>(mount_ctx);
    if (ctx == nullptr || ctx->importer == nullptr || virtual_path == nullptr || path_len == 0u ||
        out_size == nullptr) {
        return false;
    }
    try {
        u64 sz = 0u;
        if (!bof3::assets::import::ImporterStatChunk(ctx->importer, std::string_view{virtual_path, path_len}, sz)) {
            return false;
        }
        *out_size = sz;
        return true;
    } catch (...) {
        return false;
    }
}

void ProviderFreeList(void*, char** paths, usize count) {
    if (paths == nullptr) return;
    for (usize i = 0u; i < count; ++i) {
        std::free(paths[i]);
    }
    std::free(static_cast<void*>(paths));
}

bool ProviderListVirtual(void* mount_ctx, const char* prefix, usize prefix_len, char*** out_paths, usize* out_count) {
    if (out_paths != nullptr) *out_paths = nullptr;
    if (out_count != nullptr) *out_count = 0u;
    auto* ctx = static_cast<DiscProviderContext*>(mount_ctx);
    if (ctx == nullptr || ctx->importer == nullptr || out_paths == nullptr || out_count == nullptr) return false;
    if (prefix_len > 0u && prefix == nullptr) return false;
    try {
        const std::string_view pfx = prefix_len > 0u ? std::string_view{prefix, prefix_len} : std::string_view{};
        const auto listed = bof3::assets::import::ImporterListChunks(ctx->importer, pfx);
        if (listed.empty()) return true;
        auto** arr = static_cast<char**>(std::calloc(listed.size(), sizeof(char*)));
        if (arr == nullptr) return false;
        for (usize i = 0u; i < listed.size(); ++i) {
            auto* copy = static_cast<char*>(std::malloc(listed[i].size() + 1u));
            if (copy == nullptr) {
                ProviderFreeList(mount_ctx, arr, i);
                return false;
            }
            if (!listed[i].empty()) std::memcpy(copy, listed[i].data(), listed[i].size());
            copy[listed[i].size()] = '\0';
            arr[i] = copy;
        }
        *out_paths = arr;
        *out_count = listed.size();
        return true;
    } catch (...) {
        return false;
    }
}

void ProviderFreeBytes(void*, u8* bytes) {
    std::free(bytes);
}

bool ProviderDecodeAsset(void*, const char* format_id, const u8* raw, usize raw_len, SdkDecodedAsset* out_asset) {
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
    MOUNT_PROVIDER_CAP_STAT | MOUNT_PROVIDER_CAP_LIST,
    &ProviderStatVirtual,
    &ProviderListVirtual,
    &ProviderFreeList,
};

} // namespace

extern "C" {
#if defined(_WIN32)
__declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((visibility("default")))
#endif
const SdkMountProviderApi* engine_get_mount_provider(void) { // NOLINT(readability-identifier-naming) -- C11 ABI export
    return &kProviderApi;
}
}
