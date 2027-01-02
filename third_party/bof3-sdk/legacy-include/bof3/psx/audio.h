#pragma once

/* Quarantined legacy pure C11 ABI for PS1 ADPCM, CD-ROM XA, VAB, SEP/SEQ, and STR audio import. */

#include "bof3/abi/types.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define BOF3_ADPCM_BLOCK_BYTES 16U
#define BOF3_ADPCM_BLOCK_SAMPLES 28U

#define BOF3_XA_FLAG_STEREO (1U << 0)
#define BOF3_XA_FLAG_8BIT (1U << 1)
#define BOF3_XA_FLAG_HALF_RATE (1U << 2)
#define BOF3_XA_FLAG_EMPHASIS (1U << 3)

#define BOF3_STR_SECTOR_VIDEO (1U << 0)
#define BOF3_STR_SECTOR_AUDIO (1U << 1)

typedef struct bof3_adpcm_state
{
    int16_t hist[2];
    int32_t reserved;
} bof3_adpcm_state_t;

typedef struct bof3_xa_header
{
    bof3_abi_header_t header;
    uint32_t sample_rate_hz;
    uint32_t channels;
    uint32_t bits_per_sample;
    uint32_t flags;
    uint8_t file_number;
    uint8_t channel_id;
    uint8_t submode;
    uint8_t coding_info;
    uint32_t reserved;
} bof3_xa_header_t;

typedef struct bof3_xa_state
{
    bof3_adpcm_state_t channels[2];
} bof3_xa_state_t;

typedef struct bof3_vab_info
{
    bof3_abi_header_t header;
    uint32_t version;
    uint32_t program_count;
    uint32_t tone_count;
    uint32_t sample_count;
    uint32_t body_bytes;
    uint32_t flags;
} bof3_vab_info_t;

typedef struct bof3_vab_sample_info
{
    bof3_abi_header_t header;
    uint32_t index;
    uint32_t offset_bytes;
    uint32_t size_bytes;
    uint32_t sample_count;
    uint32_t loop_start_sample;
    uint32_t flags;
} bof3_vab_sample_info_t;

typedef struct bof3_sep_info
{
    bof3_abi_header_t header;
    uint32_t version;
    uint32_t sequence_count;
    uint32_t flags;
    uint32_t reserved;
} bof3_sep_info_t;

typedef struct bof3_sep_sequence_info
{
    bof3_abi_header_t header;
    uint32_t index;
    uint32_t offset_bytes;
    uint32_t size_bytes;
    uint32_t ticks_per_quarter;
    uint32_t initial_tempo_us;
    uint32_t flags;
} bof3_sep_sequence_info_t;

typedef struct bof3_str_sector_info
{
    bof3_abi_header_t header;
    uint32_t kind_flags;
    uint32_t chunk_number;
    uint32_t chunk_count;
    uint32_t frame_number;
    uint32_t payload_offset;
    uint32_t payload_size;
} bof3_str_sector_info_t;

typedef struct bof3_vab_bank_view
{
    bof3_bytes_view_t vh_bytes;
    bof3_bytes_view_t vb_bytes;
} bof3_vab_bank_view_t;

typedef struct bof3_pcm16_mut_view
{
    int16_t* data;
    size_t sample_count;
} bof3_pcm16_mut_view_t;

/* Decodes one 16-byte SPU ADPCM block into 28 signed PCM16 samples. */
BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_adpcm_decode_block(bof3_adpcm_state_t* state, const uint8_t block[BOF3_ADPCM_BLOCK_BYTES],
                        int16_t out_pcm[BOF3_ADPCM_BLOCK_SAMPLES], uint8_t* out_flags);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_adpcm_encode_block(bof3_adpcm_state_t* state, const int16_t pcm[BOF3_ADPCM_BLOCK_SAMPLES],
                        uint8_t loop_flags, uint8_t out_block[BOF3_ADPCM_BLOCK_BYTES]);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_xa_parse_header(bof3_bytes_view_t sector_2336_or_2352, bof3_xa_header_t* out_header);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_xa_decode_sector(bof3_xa_state_t* state, bof3_bytes_view_t sector_2336_or_2352,
                      int16_t* out_pcm, size_t out_sample_capacity, size_t* out_frames_written);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_vab_inspect(bof3_vab_bank_view_t bank,
                                                             bof3_vab_info_t* out_info);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_vab_get_sample_info(bof3_vab_bank_view_t bank, uint32_t sample_index,
                         bof3_vab_sample_info_t* out_info);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_vab_decode_sample_pcm16(bof3_vab_bank_view_t bank, uint32_t sample_index,
                             bof3_pcm16_mut_view_t out_pcm, size_t* out_required_samples);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_sep_inspect(bof3_bytes_view_t sep_bytes,
                                                             bof3_sep_info_t* out_info);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_sep_get_sequence_info(bof3_bytes_view_t sep_bytes, uint32_t index,
                           bof3_sep_sequence_info_t* out_info);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_sep_to_midi(bof3_bytes_view_t sep_bytes,
                                                             uint32_t index,
                                                             bof3_mut_bytes_view_t out_midi,
                                                             size_t* out_required);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_str_inspect_sector(bof3_bytes_view_t sector,
                                                                    bof3_str_sector_info_t* out_info);

#ifdef __cplusplus
}
#endif
