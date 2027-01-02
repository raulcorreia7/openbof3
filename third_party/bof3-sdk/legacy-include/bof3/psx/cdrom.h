#pragma once

/* Quarantined legacy pure C11 ABI for ISO-9660, BIN+CUE, and Mode-2/XA CD-ROM import. */

#include "bof3/abi/types.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef struct bof3_cdrom_reader bof3_cdrom_reader_t;

typedef int32_t bof3_sector_layout_t;

#define BOF3_SECTOR_LAYOUT_UNKNOWN ((bof3_sector_layout_t)0)
#define BOF3_SECTOR_LAYOUT_ISO_2048 ((bof3_sector_layout_t)1)
#define BOF3_SECTOR_LAYOUT_MODE2_2336 ((bof3_sector_layout_t)2)
#define BOF3_SECTOR_LAYOUT_RAW_2352_MODE1 ((bof3_sector_layout_t)3)
#define BOF3_SECTOR_LAYOUT_RAW_2352_MODE2 ((bof3_sector_layout_t)4)

#define BOF3_CDROM_ENTRY_FLAG_DIR (1U << 0)
#define BOF3_CDROM_ENTRY_FLAG_XA (1U << 1)
#define BOF3_CDROM_ENTRY_FLAG_AUDIO (1U << 2)
#define BOF3_CDROM_ENTRY_FLAG_INTERLEAVED (1U << 3)

#define BOF3_CDROM_VOLUME_ID_CAPACITY 36U

typedef struct bof3_cdrom_open_options
{
    bof3_abi_header_t header;
    uint32_t flags;
    uint32_t reserved;
    bof3_byte_reader_t source;
    bof3_str_view_t cue_text;
    const bof3_abi_allocator_t* allocator;
} bof3_cdrom_open_options_t;

typedef struct bof3_cdrom_info
{
    bof3_abi_header_t header;
    bof3_sector_layout_t layout;
    uint32_t flags;
    uint32_t sector_size;
    uint32_t user_data_offset;
    uint32_t user_data_size;
    uint32_t sector_count;
    uint32_t file_count;
    uint32_t reserved;
    char volume_id[BOF3_CDROM_VOLUME_ID_CAPACITY];
    uint32_t reserved_tail;
} bof3_cdrom_info_t;

typedef struct bof3_cdrom_entry
{
    bof3_abi_header_t header;
    uint32_t lba;
    uint32_t size_bytes;
    uint32_t flags;
    uint8_t file_number;
    uint8_t channel;
    uint8_t submode;
    uint8_t coding_info;
    bof3_str_view_t path;
} bof3_cdrom_entry_t;

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_cdrom_detect_layout(bof3_bytes_view_t sample, bof3_sector_layout_t* out_layout);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_cdrom_open(const bof3_cdrom_open_options_t* options,
                                                            bof3_cdrom_reader_t** out_reader);

BOF3_ABI_EXPORT void BOF3_ABI_CALL bof3_cdrom_close(bof3_cdrom_reader_t* reader);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_cdrom_get_info(const bof3_cdrom_reader_t* reader,
                                                                bof3_cdrom_info_t* out_info);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_cdrom_file_count(const bof3_cdrom_reader_t* reader,
                                                                  uint32_t* out_count);

/* Path view in out_entry remains valid until reader is closed. */
BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_cdrom_file_info(const bof3_cdrom_reader_t* reader,
                                                                 uint32_t index,
                                                                 bof3_cdrom_entry_t* out_entry);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_cdrom_find_file(const bof3_cdrom_reader_t* reader,
                                                                 bof3_str_view_t path,
                                                                 uint32_t* out_index,
                                                                 bof3_cdrom_entry_t* out_entry);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_cdrom_read_sectors(const bof3_cdrom_reader_t* reader, uint32_t start_lba,
                        uint32_t sector_count, bof3_mut_bytes_view_t out_buffer,
                        size_t* out_written);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_cdrom_read_file_range(const bof3_cdrom_reader_t* reader, uint32_t index, uint64_t offset,
                           bof3_mut_bytes_view_t out_buffer, size_t* out_written);

#ifdef __cplusplus
}
#endif
