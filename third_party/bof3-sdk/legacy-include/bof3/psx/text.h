#pragma once

/* Quarantined legacy pure C11 ABI for BOF3 binary text token streams and offset tables. */

#include "bof3/abi/types.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef int32_t bof3_text_encoding_t;

#define BOF3_TEXT_ENCODING_MESSAGE ((bof3_text_encoding_t)0)
#define BOF3_TEXT_ENCODING_RESOURCE ((bof3_text_encoding_t)1)
#define BOF3_TEXT_ENCODING_NAME ((bof3_text_encoding_t)2)
#define BOF3_TEXT_ENCODING_CREDITS ((bof3_text_encoding_t)3)
#define BOF3_TEXT_ENCODING_SAVE_TITLE ((bof3_text_encoding_t)4)

#define BOF3_TEXT_FLAG_PRESERVE_RAW_OPCODES (1U << 0)

typedef struct bof3_text_options
{
    bof3_abi_header_t header;
    bof3_text_encoding_t encoding;
    uint32_t flags;
} bof3_text_options_t;

typedef struct bof3_text_table_info
{
    bof3_abi_header_t header;
    uint32_t section_count;
    uint32_t entry_count;
    uint32_t flags;
    uint32_t reserved;
} bof3_text_table_info_t;

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_text_decode_utf8(const bof3_text_options_t* options, bof3_bytes_view_t raw_bytes,
                      bof3_mut_bytes_view_t out_utf8, size_t* out_required);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_text_encode_bytes(const bof3_text_options_t* options, bof3_str_view_t utf8_text,
                       bof3_mut_bytes_view_t out_raw, size_t* out_required);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_text_table_inspect(bof3_bytes_view_t table_bytes, bof3_text_encoding_t encoding,
                        bof3_text_table_info_t* out_info);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_text_table_read_entry(bof3_bytes_view_t table_bytes, bof3_text_encoding_t encoding,
                           uint32_t index, bof3_mut_bytes_view_t out_raw, size_t* out_required);

#ifdef __cplusplus
}
#endif
