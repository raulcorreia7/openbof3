#pragma once

/* Quarantined legacy pure C11 ABI for EMI containers and BOF3 LZ77/LZSS stream codecs. */

#include "bof3/abi/types.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define BOF3_EMI_ENTRY_FLAG_SECTOR_ALIGNED (1U << 0)

typedef struct bof3_emi_info
{
    bof3_abi_header_t header;
    uint32_t entry_count;
    uint32_t header_sectors;
    uint32_t total_bytes;
    uint32_t flags;
} bof3_emi_info_t;

typedef struct bof3_emi_entry
{
    bof3_abi_header_t header;
    uint32_t index;
    uint32_t type;
    uint32_t sector_offset;
    uint32_t size_bytes;
    uint32_t load_addr;
    uint32_t flags;
} bof3_emi_entry_t;

typedef struct bof3_emi_replacement
{
    bof3_abi_header_t header;
    uint32_t index;
    uint32_t flags;
    bof3_bytes_view_t payload;
} bof3_emi_replacement_t;

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_emi_inspect(bof3_bytes_view_t archive,
                                                             bof3_emi_info_t* out_info);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_emi_entry_info(bof3_bytes_view_t archive,
                                                                uint32_t index,
                                                                bof3_emi_entry_t* out_entry);

/* On BOF3_STATUS_BUFFER_TOO_SMALL, out_required receives the exact payload size. */
BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_emi_extract_entry(bof3_bytes_view_t archive, uint32_t index, bof3_mut_bytes_view_t out_payload,
                       size_t* out_required);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_emi_rebuild(bof3_bytes_view_t archive, const bof3_emi_replacement_t* replacements,
                 size_t replacement_count, bof3_mut_bytes_view_t out_archive, size_t* out_required);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_lz77_decode(bof3_bytes_view_t encoded,
                                                             bof3_mut_bytes_view_t out_decoded,
                                                             size_t* out_required);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_lz77_encode(bof3_bytes_view_t decoded,
                                                             bof3_mut_bytes_view_t scratch,
                                                             bof3_mut_bytes_view_t out_encoded,
                                                             size_t* out_required);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_lzss_decode(bof3_bytes_view_t encoded,
                                                             bof3_mut_bytes_view_t out_decoded,
                                                             size_t* out_required);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_lzss_encode(bof3_bytes_view_t decoded,
                                                             bof3_mut_bytes_view_t scratch,
                                                             bof3_mut_bytes_view_t out_encoded,
                                                             size_t* out_required);

#ifdef __cplusplus
}
#endif
