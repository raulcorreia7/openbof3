#include <bof3/abi/texture.h>
#include <engine/core/format/codecs.hpp>

#include "codecs_internal.hpp"

#include <algorithm>
#include <cstring>
#include <vector>

namespace {

constexpr core::usize kRgbaStride = 4u;

} // namespace

extern "C" {

bof3_status_t BOF3_ABI_CALL bof3_ktx2_inspect(bof3_bytes_view_t ktx2_bytes, bof3_ktx2_info_t* out_info) {
    if (out_info == nullptr || !codecs_abi::ValidView(ktx2_bytes) ||
        !codecs_abi::HeaderOk(&out_info->header, sizeof(*out_info))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    const core::ByteSpan raw = codecs_abi::ToByteSpan(ktx2_bytes);
    if (raw.empty()) return BOF3_STATUS_CORRUPT_DATA;

    return codecs_abi::GuardStatus([&] -> bof3_status_t {
        const auto decoded = core::detail::DecodeKtx2Levels(raw);
        if (!decoded) return BOF3_STATUS_CORRUPT_DATA;
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->header = codecs_abi::MakeHeader(sizeof(*out_info));
        out_info->vk_format = decoded->vk_format;
        out_info->width = decoded->pixel_width;
        out_info->height = decoded->pixel_height;
        out_info->depth = decoded->pixel_depth;
        out_info->layer_count = decoded->layer_count;
        out_info->face_count = decoded->face_count;
        out_info->level_count = decoded->level_count;
        out_info->supercompression_scheme = decoded->supercompression_scheme;
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_ktx2_decode_level_rgba8(bof3_bytes_view_t ktx2_bytes, core::u32 level_index,
                                                         bof3_mut_bytes_view_t scratch, bof3_mut_bytes_view_t out_rgba8,
                                                         core::usize* out_required) {
    (void)scratch;
    if (out_required == nullptr || !codecs_abi::ValidView(ktx2_bytes) || !codecs_abi::ValidMutView(scratch) ||
        !codecs_abi::ValidMutView(out_rgba8)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    const core::ByteSpan raw = codecs_abi::ToByteSpan(ktx2_bytes);
    if (raw.empty()) return BOF3_STATUS_CORRUPT_DATA;

    return codecs_abi::GuardStatus([&] -> bof3_status_t {
        const auto decoded = core::detail::DecodeKtx2Levels(raw);
        if (!decoded) return BOF3_STATUS_CORRUPT_DATA;
        const core::u32 level_count = std::max(1u, static_cast<core::u32>(decoded->levels.size()));
        if (level_index >= level_count) return BOF3_STATUS_NOT_FOUND;

        const std::vector<core::byte>* pixels = nullptr;
        if (level_index == 0u) {
            if (decoded->rgba8_level0.empty()) return BOF3_STATUS_UNSUPPORTED;
            pixels = &decoded->rgba8_level0;
        } else {
            const auto mip_idx = static_cast<core::usize>(level_index - 1u);
            if (mip_idx >= decoded->additional_mips.size()) return BOF3_STATUS_UNSUPPORTED;
            pixels = &decoded->additional_mips[mip_idx].rgba8;
        }
        if (pixels->empty() || (pixels->size() % kRgbaStride) != 0u) return BOF3_STATUS_CORRUPT_DATA;

        *out_required = pixels->size();
        if (out_rgba8.data == nullptr || out_rgba8.size < pixels->size()) return BOF3_STATUS_BUFFER_TOO_SMALL;
        std::memcpy(out_rgba8.data, pixels->data(), pixels->size());
        return BOF3_STATUS_OK;
    });
}

} // extern "C"
