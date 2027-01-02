#pragma once

/* Quarantined legacy pure C11 ABI for PS1 128 KiB memory cards (.mcr/.mcd/.srm). */

#include "bof3/abi/types.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define BOF3_MEMCARD_IMAGE_BYTES 131072U
#define BOF3_MEMCARD_FRAME_BYTES 128U
#define BOF3_MEMCARD_SLOT_BYTES 8192U
#define BOF3_MEMCARD_SLOT_COUNT 15U
#define BOF3_MEMCARD_NAME_CAPACITY 24U

typedef int32_t bof3_memcard_format_t;

#define BOF3_MEMCARD_FORMAT_UNKNOWN ((bof3_memcard_format_t)0)
#define BOF3_MEMCARD_FORMAT_RAW_MCR ((bof3_memcard_format_t)1)
#define BOF3_MEMCARD_FORMAT_VGS_MEM ((bof3_memcard_format_t)2)
#define BOF3_MEMCARD_FORMAT_DEX_GME ((bof3_memcard_format_t)3)

typedef int32_t bof3_memcard_slot_state_t;

#define BOF3_MEMCARD_SLOT_FREE ((bof3_memcard_slot_state_t)0)
#define BOF3_MEMCARD_SLOT_IN_USE_FIRST ((bof3_memcard_slot_state_t)1)
#define BOF3_MEMCARD_SLOT_IN_USE_MID ((bof3_memcard_slot_state_t)2)
#define BOF3_MEMCARD_SLOT_IN_USE_LAST ((bof3_memcard_slot_state_t)3)
#define BOF3_MEMCARD_SLOT_DELETED_FIRST ((bof3_memcard_slot_state_t)4)
#define BOF3_MEMCARD_SLOT_DELETED_MID ((bof3_memcard_slot_state_t)5)
#define BOF3_MEMCARD_SLOT_DELETED_LAST ((bof3_memcard_slot_state_t)6)
#define BOF3_MEMCARD_SLOT_CORRUPT ((bof3_memcard_slot_state_t)7)

typedef struct bof3_memcard_info
{
    bof3_abi_header_t header;
    bof3_memcard_format_t format;
    uint32_t header_offset_bytes;
    uint32_t free_slots;
    uint32_t save_count;
    uint32_t flags;
    uint32_t reserved;
} bof3_memcard_info_t;

typedef struct bof3_memcard_slot_info
{
    bof3_abi_header_t header;
    uint32_t slot_index;
    bof3_memcard_slot_state_t state;
    uint32_t byte_size;
    uint32_t next_slot;
    uint16_t region;
    uint16_t reserved;
    char name[BOF3_MEMCARD_NAME_CAPACITY];
} bof3_memcard_slot_info_t;

typedef struct bof3_memcard_save_entry
{
    bof3_abi_header_t header;
    uint32_t first_slot;
    uint32_t block_count;
    uint32_t byte_size;
    uint32_t flags;
    char name[BOF3_MEMCARD_NAME_CAPACITY];
} bof3_memcard_save_entry_t;

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_memcard_detect_format(bof3_bytes_view_t image, bof3_memcard_info_t* out_info);

BOF3_ABI_EXPORT uint8_t BOF3_ABI_CALL
bof3_memcard_frame_checksum(const uint8_t frame[BOF3_MEMCARD_FRAME_BYTES]);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_memcard_validate(bof3_bytes_view_t image,
                                                                  bof3_memcard_info_t* out_info);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_memcard_format_blank(bof3_mut_bytes_view_t out_image);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_memcard_read_slot_info(bof3_bytes_view_t image, uint32_t slot_index,
                            bof3_memcard_slot_info_t* out_info);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_memcard_read_slot(bof3_bytes_view_t image, uint32_t slot_index,
                       uint8_t out_slot[BOF3_MEMCARD_SLOT_BYTES]);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_memcard_write_slot(bof3_mut_bytes_view_t image, uint32_t slot_index, bof3_str_view_t name,
                        const uint8_t slot_data[BOF3_MEMCARD_SLOT_BYTES]);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_memcard_list_saves(bof3_bytes_view_t image, bof3_memcard_save_entry_t* out_entries,
                        size_t entry_capacity, size_t* out_count);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_memcard_read_save(bof3_bytes_view_t image,
                                                                   bof3_str_view_t name,
                                                                   bof3_mut_bytes_view_t out_data,
                                                                   size_t* out_required);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_memcard_write_save(bof3_mut_bytes_view_t image,
                                                                    bof3_str_view_t name,
                                                                    bof3_bytes_view_t data);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_memcard_delete_save(bof3_mut_bytes_view_t image,
                                                                     bof3_str_view_t name);

#ifdef __cplusplus
}
#endif
