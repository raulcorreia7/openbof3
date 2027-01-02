#pragma once

/* Pure C11 ABI for modern GPU texture container inspection and decoding (KTX2). */

#include "bof3/abi/types.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef struct bof3_ktx2_info
{
    bof3_abi_header_t header;
    uint32_t vk_format;
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    uint32_t layer_count;
    uint32_t face_count;
    uint32_t level_count;
    uint32_t supercompression_scheme;
    uint32_t reserved;
} bof3_ktx2_info_t;

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_ktx2_inspect(bof3_bytes_view_t ktx2_bytes,
                                                              bof3_ktx2_info_t* out_info);

/* Decodes one KTX2 mip level to RGBA8888 using caller-owned scratch and output buffers. */
BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_ktx2_decode_level_rgba8(
    bof3_bytes_view_t ktx2_bytes, uint32_t level_index, bof3_mut_bytes_view_t scratch,
    bof3_mut_bytes_view_t out_rgba8, size_t* out_required);

#ifdef __cplusplus
}
#endif
