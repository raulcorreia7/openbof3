#ifndef OPENBOF_FFI_H
#define OPENBOF_FFI_H

/**
 * @file ffi.h
 * @brief Coarse C11 ABI for retail content inspection and memory card codecs.
 *
 * All functions return status codes instead of raising exceptions across the
 * library boundary. Slot indices are 1-based (1..15) to match the hardware
 * directory frame and data block numbering.
 */

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) || defined(__CYGWIN__)
  #if defined(OPENBOF_FFI_BUILD)
    #define OPENBOF_FFI_API __declspec(dllexport)
  #else
    #define OPENBOF_FFI_API __declspec(dllimport)
  #endif
#elif defined(__GNUC__) || defined(__clang__)
  #define OPENBOF_FFI_API __attribute__((visibility("default")))
#else
  #define OPENBOF_FFI_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define OPENBOF_FFI_ABI_VERSION UINT32_C(2)

#define OPENBOF_MEMCARD_SIZE ((size_t)131072)
#define OPENBOF_MEMCARD_FRAME_SIZE ((size_t)128)
#define OPENBOF_MEMCARD_BLOCK_SIZE ((size_t)8192)
#define OPENBOF_MEMCARD_SLOT_COUNT ((uint32_t)15)
#define OPENBOF_MEMCARD_NAME_CAPACITY ((size_t)21)

typedef enum openbof_status { /* NOLINT(performance-enum-size) -- C11 ABI enum layout */
                              OPENBOF_STATUS_OK = 0,
                              OPENBOF_STATUS_INVALID_ARGUMENT = 1,
                              OPENBOF_STATUS_INVALID_FORMAT = 2,
                              OPENBOF_STATUS_OUT_OF_RANGE = 3,
                              OPENBOF_STATUS_INTERNAL_ERROR = 4,
                              OPENBOF_STATUS_BUFFER_TOO_SMALL = 5
} openbof_status_t;

typedef struct openbof_memcard_slot_info {
    uint32_t state;
    uint32_t size;
    uint16_t next_block;
    uint8_t occupied;
    uint8_t reserved;
    char filename[OPENBOF_MEMCARD_NAME_CAPACITY];
} openbof_memcard_slot_info_t;

typedef struct openbof_emi_info {
    uint32_t version;
    uint32_t entry_count;
    uint32_t sector_size;
    char magic[9];
} openbof_emi_info_t;

typedef struct openbof_emi_entry_info {
    uint64_t offset;
    uint32_t size;
    uint32_t ram_ptr;
    uint32_t first_word;
    uint16_t file_type;
    uint16_t table_unknown;
} openbof_emi_entry_info_t;

typedef enum openbof_tim_mode { /* NOLINT(performance-enum-size) -- C11 ABI enum layout */
                                OPENBOF_TIM_MODE_INDEXED4 = 0,
                                OPENBOF_TIM_MODE_INDEXED8 = 1,
                                OPENBOF_TIM_MODE_DIRECT15 = 2,
                                OPENBOF_TIM_MODE_DIRECT24 = 3
} openbof_tim_mode_t;

typedef struct openbof_tim_info {
    uint32_t mode;
    uint32_t flags;
    uint8_t has_clut;
    uint8_t reserved[3];
    uint16_t clut_x;
    uint16_t clut_y;
    uint16_t clut_width_words;
    uint16_t clut_height;
    uint16_t image_x;
    uint16_t image_y;
    uint16_t image_width_words;
    uint16_t image_height;
    uint32_t pixel_width;
    uint32_t pixel_height;
} openbof_tim_info_t;

typedef struct openbof_vab_info {
    uint32_t version;
    uint32_t id;
    uint32_t bank_bytes;
    uint32_t header_bytes;
    uint32_t body_bytes;
    uint32_t program_blocks;
    uint32_t tone_count;
    uint32_t sample_count;
    uint32_t adpcm_frames;
} openbof_vab_info_t;

/** Returns OPENBOF_FFI_ABI_VERSION for the loaded library. */
OPENBOF_FFI_API uint32_t openbof_ffi_abi_version(void);

/** Computes the XOR checksum over bytes [0..126] of a 128-byte memory card frame. */
OPENBOF_FFI_API openbof_status_t openbof_memcard_frame_checksum(const uint8_t* frame, size_t frame_len,
                                                                uint8_t* out_checksum);

/** Validates a 128 KiB memory card image and writes 1 (valid) or 0 (invalid) to out_valid. */
OPENBOF_FFI_API openbof_status_t openbof_memcard_validate(const uint8_t* card, size_t card_len, uint8_t* out_valid);

/** Formats out_card (must be OPENBOF_MEMCARD_SIZE bytes) as a blank memory card image. */
OPENBOF_FFI_API openbof_status_t openbof_memcard_format_blank(uint8_t* out_card, size_t card_len);

/**
 * Reads metadata (and optionally raw 8 KiB block data) for 1-based slot [1..15].
 * Pass out_data == NULL and data_len == 0 to read metadata only.
 */
OPENBOF_FFI_API openbof_status_t openbof_memcard_read_slot(const uint8_t* card, size_t card_len, uint32_t slot,
                                                           openbof_memcard_slot_info_t* out_info, uint8_t* out_data,
                                                           size_t data_len);

/**
 * Writes a single-block entry and payload to 1-based slot [1..15].
 * Pass data == NULL and data_len == 0 to zero-fill the 8 KiB block.
 */
OPENBOF_FFI_API openbof_status_t openbof_memcard_write_slot(uint8_t* card, size_t card_len, uint32_t slot,
                                                            const char* filename, const uint8_t* data, size_t data_len);

/** Parses and summarizes an EMI archive container. */
OPENBOF_FFI_API openbof_status_t openbof_emi_inspect(const uint8_t* bytes, size_t len, openbof_emi_info_t* out_info);

/** Parses an EMI archive container and writes metadata for 0-based entry index. */
OPENBOF_FFI_API openbof_status_t openbof_emi_entry_info(const uint8_t* bytes, size_t len, uint32_t index,
                                                        openbof_emi_entry_info_t* out_entry);

/**
 * Extracts the raw payload of 0-based EMI entry index.
 * Pass out_buf == NULL and buf_cap == 0 to query required size in out_written.
 * Returns OPENBOF_STATUS_BUFFER_TOO_SMALL (and writes required size) if buf_cap is insufficient.
 */
OPENBOF_FFI_API openbof_status_t openbof_emi_extract_entry(const uint8_t* bytes, size_t len, uint32_t index,
                                                           uint8_t* out_buf, size_t buf_cap, size_t* out_written);

/** Decodes and summarizes a TIM texture image. */
OPENBOF_FFI_API openbof_status_t openbof_tim_inspect(const uint8_t* bytes, size_t len, openbof_tim_info_t* out_info);

/**
 * Decodes a 4bpp, 8bpp, 15bpp, or 24bpp TIM image to RGBA8888 using the given 0-based CLUT row.
 * Alpha encoding for 15-bit words: 0x0000 -> 0x00, STP bit set -> 0x80, otherwise 0xFF.
 * 24bpp pixels are emitted with opaque alpha 0xFF.
 * Pass out_rgba == NULL and rgba_cap == 0 to query out_width/out_height.
 * Returns OPENBOF_STATUS_BUFFER_TOO_SMALL (and writes dimensions) if rgba_cap is insufficient.
 */
OPENBOF_FFI_API openbof_status_t openbof_tim_decode_rgba8(const uint8_t* bytes, size_t len, uint32_t clut_row,
                                                          uint8_t* out_rgba, size_t rgba_cap, uint32_t* out_width,
                                                          uint32_t* out_height);

/** Parses and validates a VAB header/body pair (.vh + .vb) and writes summary info. */
OPENBOF_FFI_API openbof_status_t openbof_vab_inspect(const uint8_t* vh_bytes, size_t vh_len, const uint8_t* vb_bytes,
                                                     size_t vb_len, openbof_vab_info_t* out_info);

/** Resolves the byte offset and length in vb_bytes for 1-based VAB sample_index [1..sample_count]. */
OPENBOF_FFI_API openbof_status_t openbof_vab_sample_info(const uint8_t* vh_bytes, size_t vh_len,
                                                         const uint8_t* vb_bytes, size_t vb_len, uint32_t sample_index,
                                                         uint64_t* out_offset, uint32_t* out_bytes);

/**
 * Decodes 1-based VAB sample_index [1..sample_count] from SPU ADPCM blocks into mono PCM16 samples.
 * Pass out_pcm == NULL and pcm_cap_samples == 0 to query required sample count in out_samples.
 * Returns OPENBOF_STATUS_BUFFER_TOO_SMALL (and writes required count) if pcm_cap_samples is insufficient.
 */
OPENBOF_FFI_API openbof_status_t openbof_vab_decode_sample_pcm16(const uint8_t* vh_bytes, size_t vh_len,
                                                                 const uint8_t* vb_bytes, size_t vb_len,
                                                                 uint32_t sample_index, int16_t* out_pcm,
                                                                 size_t pcm_cap_samples, size_t* out_samples);

#ifdef __cplusplus
}
#endif

#endif /* OPENBOF_FFI_H */
