#pragma once

/* Quarantined legacy pure C11 ABI for PS1 TIM and CLUT image import.
 * Canonical TIM header flags follow the Sony PS1 spec (bit 3 CF = 0x08,
 * bits 0..2 PMD = 0x07). Modern GPU containers (KTX2) live in bof3/abi/texture.h. */

#include "bof3/abi/types.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef int32_t bof3_tim_mode_t;

#define BOF3_TIM_MODE_4BPP ((bof3_tim_mode_t)0)
#define BOF3_TIM_MODE_8BPP ((bof3_tim_mode_t)1)
#define BOF3_TIM_MODE_16BPP ((bof3_tim_mode_t)2)
#define BOF3_TIM_MODE_24BPP ((bof3_tim_mode_t)3)

#define BOF3_TIM_SPEC_PMD_MASK 0x07U
#define BOF3_TIM_SPEC_CF_BIT 0x08U

#define BOF3_TIM_FLAG_HAS_CLUT (1U << 0)

#define BOF3_TIM_DECODE_FLAG_STP_ALPHA (1U << 0)

typedef struct bof3_tim_info
{
    bof3_abi_header_t header;
    bof3_tim_mode_t mode;
    uint32_t flags;
    uint32_t width;
    uint32_t height;
    uint16_t pixel_x;
    uint16_t pixel_y;
    uint16_t clut_x;
    uint16_t clut_y;
    uint16_t clut_width;
    uint16_t clut_height;
    uint32_t reserved;
} bof3_tim_info_t;

typedef struct bof3_tim_decode_options
{
    bof3_abi_header_t header;
    uint32_t flags;
    uint32_t clut_row;
} bof3_tim_decode_options_t;

typedef struct bof3_tim_encode_options
{
    bof3_abi_header_t header;
    bof3_tim_mode_t mode;
    uint32_t flags;
    uint32_t width;
    uint32_t height;
    uint16_t pixel_x;
    uint16_t pixel_y;
    uint16_t clut_x;
    uint16_t clut_y;
    uint16_t clut_colors;
    uint16_t reserved;
} bof3_tim_encode_options_t;

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_tim_inspect(bof3_bytes_view_t tim_bytes,
                                                             bof3_tim_info_t* out_info);

/* Decodes RGBA8888 (4 * width * height bytes). out_required receives exact size. */
BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_tim_decode_rgba8(bof3_bytes_view_t tim_bytes, const bof3_tim_decode_options_t* options,
                      bof3_mut_bytes_view_t out_rgba8, size_t* out_required);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_tim_encode(const bof3_tim_encode_options_t* options,
                                                            bof3_bytes_view_t pixel_data,
                                                            bof3_bytes_view_t clut_bgr555_data,
                                                            bof3_mut_bytes_view_t out_tim,
                                                            size_t* out_required);

/* Converts packed 16-bit BGR555+STP CLUT entries to RGBA8888. */
BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_clut_decode_rgba8(bof3_bytes_view_t clut_bgr555,
                                                                   uint32_t flags,
                                                                   bof3_mut_bytes_view_t out_rgba8,
                                                                   size_t* out_required);

#ifdef __cplusplus
}
#endif
