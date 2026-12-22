#include <openbof/ffi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef OPENBOF_GOLDEN_DIR_ENV
  #define OPENBOF_GOLDEN_DIR_ENV "OPENBOF_GOLDEN_DIR"
#endif

static void zero_bytes(void* dst, size_t n) {
    unsigned char* p = (unsigned char*)dst;
    for (size_t i = 0; i < n; ++i) {
        p[i] = 0;
    }
}

static void copy_bytes(void* dst, const void* src, size_t n) {
    unsigned char* d = (unsigned char*)dst;
    const unsigned char* s = (const unsigned char*)src;
    for (size_t i = 0; i < n; ++i) {
        d[i] = s[i];
    }
}

static void write_int_stderr(int value) {
    char digits[32];
    size_t pos = sizeof(digits);
    unsigned int u = (value < 0) ? (unsigned int)(-(value + 1)) + 1U : (unsigned int)value;
    do {
        digits[--pos] = (char)('0' + (u % 10U));
        u /= 10U;
    } while (u != 0U);
    if (value < 0) {
        digits[--pos] = '-';
    }
    (void)fwrite(digits + pos, 1, sizeof(digits) - pos, stderr);
}

static int report_failure(const char* file, int line, const char* expr) {
    (void)fputs("FAIL ", stderr);
    (void)fputs(file, stderr);
    (void)fputc(':', stderr);
    write_int_stderr(line);
    (void)fputs(": ", stderr);
    (void)fputs(expr, stderr);
    (void)fputc('\n', stderr);
    return 1;
}

#define CHECK(expr)                                                                                                    \
    do {                                                                                                               \
        if (!(expr)) {                                                                                                 \
            return report_failure(__FILE__, __LINE__, #expr);                                                          \
        }                                                                                                              \
    } while (0)

#define CHECK_FAIL(expr)                                                                                               \
    do {                                                                                                               \
        if (!(expr)) {                                                                                                 \
            (void)report_failure(__FILE__, __LINE__, #expr);                                                           \
            goto fail;                                                                                                 \
        }                                                                                                              \
    } while (0)

static uint8_t* read_all(const char* dir, const char* name, size_t* out_len) {
    char path[1024];
    const size_t dir_len = strlen(dir);
    const size_t name_len = strlen(name);
    if (dir_len >= sizeof(path) || name_len >= sizeof(path) - dir_len - 1U) {
        return NULL;
    }
    copy_bytes(path, dir, dir_len);
    path[dir_len] = '/';
    copy_bytes(path + dir_len + 1U, name, name_len);
    path[dir_len + 1U + name_len] = '\0';
    FILE* file = fopen(path, "rb");
    if (!file) {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    long size = ftell(file);
    if (size < 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    size_t len = (size_t)size;
    uint8_t* buf = (uint8_t*)malloc(len > 0 ? len : 1);
    if (!buf) {
        fclose(file);
        return NULL;
    }
    if (len > 0 && fread(buf, 1, len, file) != len) {
        free(buf);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *out_len = len;
    return buf;
}

static const char* golden_dir(void) {
    const char* preferred = getenv("OPENBOF_GOLDEN_DIR");
    if (preferred && *preferred) {
        return preferred;
    }
    const char* configured = getenv(OPENBOF_GOLDEN_DIR_ENV);
    if (configured && *configured) {
        return configured;
    }
    return NULL;
}

static void write_u16_le(uint8_t* dst, uint16_t value) {
    dst[0] = (uint8_t)(value & 0xFFU);
    dst[1] = (uint8_t)((value >> 8U) & 0xFFU);
}

static void write_u32_le(uint8_t* dst, uint32_t value) {
    dst[0] = (uint8_t)(value & 0xFFU);
    dst[1] = (uint8_t)((value >> 8U) & 0xFFU);
    dst[2] = (uint8_t)((value >> 16U) & 0xFFU);
    dst[3] = (uint8_t)((value >> 24U) & 0xFFU);
}

static size_t write_tim_block(uint8_t* dst, uint16_t x, uint16_t y, uint16_t width, uint16_t height,
                              const uint16_t* words) {
    size_t count = (size_t)width * (size_t)height;
    uint32_t block_bytes = (uint32_t)(12U + count * 2U);
    write_u32_le(dst, block_bytes);
    write_u16_le(dst + 4, x);
    write_u16_le(dst + 6, y);
    write_u16_le(dst + 8, width);
    write_u16_le(dst + 10, height);
    for (size_t i = 0; i < count; ++i) {
        write_u16_le(dst + 12 + i * 2, words[i]);
    }
    return (size_t)block_bytes;
}

static size_t build_tim(uint8_t* out, uint32_t flags, const uint16_t* clut_words, uint16_t clut_w, uint16_t clut_h,
                        const uint16_t* img_words, uint16_t img_w, uint16_t img_h) {
    write_u32_le(out, UINT32_C(0x10));
    write_u32_le(out + 4, flags);
    size_t at = 8;
    if ((flags & 8U) != 0U) {
        at += write_tim_block(out + at, 0, 0, clut_w, clut_h, clut_words);
    }
    at += write_tim_block(out + at, 0, 0, img_w, img_h, img_words);
    return at;
}

static int test_abi_and_memcard_roundtrip(void) {
    CHECK(OPENBOF_FFI_ABI_VERSION == UINT32_C(2));
    CHECK(openbof_ffi_abi_version() == OPENBOF_FFI_ABI_VERSION);

    int rc = 1;
    uint8_t* card = (uint8_t*)malloc(OPENBOF_MEMCARD_SIZE);
    uint8_t* payload = (uint8_t*)calloc(OPENBOF_MEMCARD_BLOCK_SIZE, 1);
    uint8_t* read_back = (uint8_t*)calloc(OPENBOF_MEMCARD_BLOCK_SIZE, 1);
    CHECK_FAIL(card != NULL && payload != NULL && read_back != NULL);

    CHECK_FAIL(openbof_memcard_format_blank(card, OPENBOF_MEMCARD_SIZE) == OPENBOF_STATUS_OK);

    uint8_t valid = 0;
    CHECK_FAIL(openbof_memcard_validate(card, OPENBOF_MEMCARD_SIZE, &valid) == OPENBOF_STATUS_OK);
    CHECK_FAIL(valid == 1);

    uint8_t csum = 0;
    CHECK_FAIL(openbof_memcard_frame_checksum(card, OPENBOF_MEMCARD_FRAME_SIZE, &csum) == OPENBOF_STATUS_OK);
    CHECK_FAIL(csum == 14);
    CHECK_FAIL(openbof_memcard_frame_checksum(card + OPENBOF_MEMCARD_FRAME_SIZE, OPENBOF_MEMCARD_FRAME_SIZE, &csum) ==
               OPENBOF_STATUS_OK);
    CHECK_FAIL(csum == 160);

    payload[0] = 0x53;
    payload[OPENBOF_MEMCARD_BLOCK_SIZE - 1] = 0xA5;
    CHECK_FAIL(openbof_memcard_write_slot(card, OPENBOF_MEMCARD_SIZE, 1, "BASLUS-00422TEST", payload,
                                          OPENBOF_MEMCARD_BLOCK_SIZE) == OPENBOF_STATUS_OK);
    CHECK_FAIL(openbof_memcard_validate(card, OPENBOF_MEMCARD_SIZE, &valid) == OPENBOF_STATUS_OK);
    CHECK_FAIL(valid == 1);

    openbof_memcard_slot_info_t info;
    CHECK_FAIL(openbof_memcard_read_slot(card, OPENBOF_MEMCARD_SIZE, 1, &info, read_back, OPENBOF_MEMCARD_BLOCK_SIZE) ==
               OPENBOF_STATUS_OK);
    CHECK_FAIL(info.occupied == 1);
    CHECK_FAIL(info.size == OPENBOF_MEMCARD_BLOCK_SIZE);
    CHECK_FAIL(info.next_block == UINT16_C(0xFFFF));
    CHECK_FAIL(strcmp(info.filename, "BASLUS-00422TEST") == 0);
    CHECK_FAIL(memcmp(read_back, payload, OPENBOF_MEMCARD_BLOCK_SIZE) == 0);

    /* Error mapping checks. */
    CHECK_FAIL(openbof_memcard_read_slot(card, OPENBOF_MEMCARD_SIZE, 0, &info, NULL, 0) == OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK_FAIL(openbof_memcard_read_slot(card, OPENBOF_MEMCARD_SIZE, 16, &info, NULL, 0) ==
               OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK_FAIL(openbof_memcard_format_blank(card, 128) == OPENBOF_STATUS_INVALID_ARGUMENT);
    CHECK_FAIL(openbof_tim_inspect(card, 4, NULL) == OPENBOF_STATUS_INVALID_ARGUMENT);

    card[0] = 'X';
    CHECK_FAIL(openbof_memcard_validate(card, OPENBOF_MEMCARD_SIZE, &valid) == OPENBOF_STATUS_OK);
    CHECK_FAIL(valid == 0);
    rc = 0;

fail:
    free(read_back);
    free(payload);
    free(card);
    return rc;
}

static int test_synthetic_emi_extract(void) {
    uint8_t emi[4096];
    zero_bytes(emi, sizeof(emi));
    write_u32_le(emi, 2);
    write_u32_le(emi + 4, 0);
    copy_bytes(emi + 8, "MATH_TBL", 8);
    /* Entry 0: 16 bytes; Entry 1: 0 bytes. */
    write_u32_le(emi + 16, 16);
    write_u32_le(emi + 20, UINT32_C(0x80010000));
    write_u32_le(emi + 32, 0);
    write_u32_le(emi + 36, UINT32_C(0x80020000));
    for (uint8_t i = 0; i < 16; ++i) {
        emi[2048 + i] = (uint8_t)(0x10U + i);
    }

    size_t written = 999;
    CHECK(openbof_emi_extract_entry(emi, sizeof(emi), 0, NULL, 1, &written) == OPENBOF_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_emi_extract_entry(emi, sizeof(emi), 0, NULL, 0, &written) == OPENBOF_STATUS_OK);
    CHECK(written == 16);

    uint8_t out[16];
    zero_bytes(out, sizeof(out));
    CHECK(openbof_emi_extract_entry(emi, sizeof(emi), 0, out, 15, &written) == OPENBOF_STATUS_BUFFER_TOO_SMALL);
    CHECK(written == 16);
    CHECK(openbof_emi_extract_entry(emi, sizeof(emi), 0, out, sizeof(out), &written) == OPENBOF_STATUS_OK);
    CHECK(written == 16);
    CHECK(memcmp(out, emi + 2048, 16) == 0);

    CHECK(openbof_emi_extract_entry(emi, sizeof(emi), 1, NULL, 0, &written) == OPENBOF_STATUS_OK);
    CHECK(written == 0);
    CHECK(openbof_emi_extract_entry(emi, sizeof(emi), 1, out, 0, &written) == OPENBOF_STATUS_OK);
    CHECK(written == 0);
    CHECK(openbof_emi_extract_entry(emi, sizeof(emi), 2, out, sizeof(out), &written) == OPENBOF_STATUS_OUT_OF_RANGE);
    return 0;
}

static int test_synthetic_tim_4bpp(void) {
    uint16_t clut[32];
    zero_bytes(clut, sizeof(clut));
    clut[0] = UINT16_C(0x0000);
    clut[1] = UINT16_C(0x8000);
    clut[2] = UINT16_C(0x001F);
    clut[3] = UINT16_C(0x7FFF);
    clut[16] = UINT16_C(0x03E0);
    clut[17] = UINT16_C(0x7C00);
    clut[18] = UINT16_C(0x8004);
    clut[19] = UINT16_C(0x0001);
    const uint16_t img[1] = {UINT16_C(0x3210)};
    uint8_t tim[128];
    size_t len = build_tim(tim, 8U, clut, 16, 2, img, 1, 1);

    uint32_t w = 0;
    uint32_t h = 0;
    uint8_t rgba[16];
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, NULL, 1, &w, &h) == OPENBOF_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, NULL, 0, &w, &h) == OPENBOF_STATUS_OK);
    CHECK(w == 4 && h == 1);
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, rgba, 15, &w, &h) == OPENBOF_STATUS_BUFFER_TOO_SMALL);
    CHECK(w == 4 && h == 1);
    CHECK(openbof_tim_decode_rgba8(tim, len, 2, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_OUT_OF_RANGE);

    const uint8_t exp0[16] = {0, 0, 0, 0x00, 0, 0, 0, 0x80, 0xFF, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_OK);
    CHECK(memcmp(rgba, exp0, sizeof(exp0)) == 0);

    const uint8_t exp1[16] = {0, 0xFF, 0, 0xFF, 0, 0, 0xFF, 0xFF, 33, 0, 0, 0x80, 8, 0, 0, 0xFF};
    CHECK(openbof_tim_decode_rgba8(tim, len, 1, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_OK);
    CHECK(memcmp(rgba, exp1, sizeof(exp1)) == 0);

    /* Indexed TIM missing CLUT block returns OUT_OF_RANGE. */
    size_t no_clut_len = build_tim(tim, 0U, NULL, 0, 0, img, 1, 1);
    CHECK(openbof_tim_decode_rgba8(tim, no_clut_len, 0, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_OUT_OF_RANGE);
    return 0;
}

static int test_synthetic_tim_other_modes(void) {
    uint8_t tim[128];
    uint8_t rgba[16];
    uint32_t w = 0;
    uint32_t h = 0;

    /* 8bpp valid + out-of-bounds CLUT index. */
    const uint16_t clut8[4] = {UINT16_C(0x0000), UINT16_C(0x001F), UINT16_C(0x83E0), UINT16_C(0x7C00)};
    const uint16_t img8_ok[1] = {UINT16_C(0x0201)};
    size_t len = build_tim(tim, 9U, clut8, 4, 1, img8_ok, 1, 1);
    const uint8_t exp8[8] = {0xFF, 0, 0, 0xFF, 0, 0xFF, 0, 0x80};
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_OK);
    CHECK(w == 2 && h == 1 && memcmp(rgba, exp8, sizeof(exp8)) == 0);

    const uint16_t img8_bad[1] = {UINT16_C(0x0501)};
    len = build_tim(tim, 9U, clut8, 4, 1, img8_bad, 1, 1);
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_INVALID_FORMAT);

    /* 15bpp direct color. */
    const uint16_t img15[4] = {UINT16_C(0x0000), UINT16_C(0x8000), UINT16_C(0x801F), UINT16_C(0x7FFF)};
    len = build_tim(tim, 2U, NULL, 0, 0, img15, 4, 1);
    const uint8_t exp15[16] = {0, 0, 0, 0x00, 0, 0, 0, 0x80, 0xFF, 0, 0, 0x80, 0xFF, 0xFF, 0xFF, 0xFF};
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_OK);
    CHECK(w == 4 && h == 1 && memcmp(rgba, exp15, sizeof(exp15)) == 0);

    /* 24bpp direct color (3 words = 6 bytes = 2 pixels) + non-multiple-of-3 rejection. */
    const uint16_t img24[3] = {UINT16_C(0x2211), UINT16_C(0xAA33), UINT16_C(0xCCBB)};
    len = build_tim(tim, 3U, NULL, 0, 0, img24, 3, 1);
    const uint8_t exp24[8] = {0x11, 0x22, 0x33, 0xFF, 0xAA, 0xBB, 0xCC, 0xFF};
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_OK);
    CHECK(w == 2 && h == 1 && memcmp(rgba, exp24, sizeof(exp24)) == 0);

    const uint16_t img24_bad[2] = {0, 0};
    len = build_tim(tim, 3U, NULL, 0, 0, img24_bad, 2, 1);
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_INVALID_FORMAT);
    return 0;
}

static int test_synthetic_vab_decode(void) {
    /* 0-program VAB header: 32 + 128*16 + 256*2 = 2592 bytes. */
    uint8_t vh[2592];
    uint8_t vb[48];
    zero_bytes(vh, sizeof(vh));
    zero_bytes(vb, sizeof(vb));
    copy_bytes(vh, "pBAV", 4);
    write_u32_le(vh + 4, 7);
    write_u32_le(vh + 12, (uint32_t)(sizeof(vh) + sizeof(vb)));
    write_u16_le(vh + 22, 2);       /* sample_count */
    write_u16_le(vh + 2080 + 2, 2); /* sample 1: 16 bytes (1 block) */
    write_u16_le(vh + 2080 + 4, 4); /* sample 2: 32 bytes (2 blocks) */

    /* Sample 1: filter 1, shift 8, nibbles 7, 7, 0 -> [112, 217, 203]. */
    vb[0] = 0x18;
    vb[1] = 0x01;
    vb[2] = 0x77;

    /* Sample 2 block 0: filter 0, reserved shift 15 (acts as 9), nibbles 7, -1, last nibble 7. */
    vb[16] = 0x0F;
    vb[18] = 0xF7;
    vb[31] = 0x70;
    /* Sample 2 block 1: filter 6 (acts as 0 per psx-formats), shift 0, nibble 7 -> 28672 with no pred. */
    vb[32] = 0x60;
    vb[33] = 0x01;
    vb[34] = 0x07;

    uint64_t offset = 0;
    uint32_t bytes = 0;
    CHECK(openbof_vab_sample_info(vh, sizeof(vh), vb, sizeof(vb), 0, &offset, &bytes) == OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK(openbof_vab_sample_info(vh, sizeof(vh), vb, sizeof(vb), 3, &offset, &bytes) == OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK(openbof_vab_sample_info(vh, sizeof(vh), vb, sizeof(vb), 1, &offset, &bytes) == OPENBOF_STATUS_OK);
    CHECK(offset == 0 && bytes == 16);
    CHECK(openbof_vab_sample_info(vh, sizeof(vh), vb, sizeof(vb), 2, &offset, &bytes) == OPENBOF_STATUS_OK);
    CHECK(offset == 16 && bytes == 32);
    CHECK(openbof_vab_sample_info(vh, sizeof(vh), vb, 32, 2, &offset, &bytes) == OPENBOF_STATUS_INVALID_FORMAT);

    size_t count = 0;
    int16_t pcm[56];
    CHECK(openbof_vab_decode_sample_pcm16(vh, sizeof(vh), vb, sizeof(vb), 1, NULL, 1, &count) ==
          OPENBOF_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_vab_decode_sample_pcm16(vh, sizeof(vh), vb, sizeof(vb), 1, NULL, 0, &count) == OPENBOF_STATUS_OK);
    CHECK(count == 28);
    CHECK(openbof_vab_decode_sample_pcm16(vh, sizeof(vh), vb, sizeof(vb), 1, pcm, 27, &count) ==
          OPENBOF_STATUS_BUFFER_TOO_SMALL);
    CHECK(count == 28);
    CHECK(openbof_vab_decode_sample_pcm16(vh, sizeof(vh), vb, sizeof(vb), 1, pcm, 28, &count) == OPENBOF_STATUS_OK);
    CHECK(count == 28 && pcm[0] == 112 && pcm[1] == 217 && pcm[2] == 203 && pcm[27] == 35);

    CHECK(openbof_vab_decode_sample_pcm16(vh, sizeof(vh), vb, sizeof(vb), 2, pcm, 56, &count) == OPENBOF_STATUS_OK);
    CHECK(count == 56 && pcm[0] == 56 && pcm[1] == -8 && pcm[27] == 56 && pcm[28] == 28672);
    return 0;
}

static int test_synthetic_codecs(void) {
    if (test_synthetic_emi_extract() != 0 || test_synthetic_tim_4bpp() != 0 || test_synthetic_tim_other_modes() != 0) {
        return 1;
    }
    return test_synthetic_vab_decode();
}

static int test_golden_memcard(const char* dir) {
    int rc = 1;
    size_t len = 0;
    uint8_t* blank = read_all(dir, "memcard_blank.mcr", &len);
    uint8_t* one_slot = NULL;
    CHECK_FAIL(blank != NULL);
    CHECK_FAIL(len == OPENBOF_MEMCARD_SIZE);
    uint8_t valid = 0;
    CHECK_FAIL(openbof_memcard_validate(blank, len, &valid) == OPENBOF_STATUS_OK);
    CHECK_FAIL(valid == 1);
    free(blank);
    blank = NULL;

    one_slot = read_all(dir, "memcard_one_slot.mcr", &len);
    CHECK_FAIL(one_slot != NULL);
    CHECK_FAIL(len == OPENBOF_MEMCARD_SIZE);
    CHECK_FAIL(openbof_memcard_validate(one_slot, len, &valid) == OPENBOF_STATUS_OK);
    CHECK_FAIL(valid == 1);
    uint8_t frame1_csum = 0;
    CHECK_FAIL(openbof_memcard_frame_checksum(one_slot + OPENBOF_MEMCARD_FRAME_SIZE, OPENBOF_MEMCARD_FRAME_SIZE,
                                              &frame1_csum) == OPENBOF_STATUS_OK);
    CHECK_FAIL(frame1_csum == 100);
    openbof_memcard_slot_info_t slot_info;
    CHECK_FAIL(openbof_memcard_read_slot(one_slot, len, 1, &slot_info, NULL, 0) == OPENBOF_STATUS_OK);
    CHECK_FAIL(slot_info.occupied == 1);
    CHECK_FAIL(strcmp(slot_info.filename, "BASLUS-00422TEST") == 0);
    rc = 0;

fail:
    free(one_slot);
    free(blank);
    return rc;
}

static int test_golden_emi(const char* dir) {
    int rc = 1;
    size_t len = 0;
    uint8_t* emi = read_all(dir, "synthetic.emi", &len);
    uint8_t* tim = NULL;
    CHECK_FAIL(emi != NULL);
    CHECK_FAIL(len == 6144);
    openbof_emi_info_t emi_info;
    CHECK_FAIL(openbof_emi_inspect(emi, len, &emi_info) == OPENBOF_STATUS_OK);
    CHECK_FAIL(emi_info.version == 0);
    CHECK_FAIL(emi_info.entry_count == 2);
    CHECK_FAIL(emi_info.sector_size == 2048);
    CHECK_FAIL(strcmp(emi_info.magic, "MATH_TBL") == 0);
    openbof_emi_entry_info_t e0;
    openbof_emi_entry_info_t e1;
    CHECK_FAIL(openbof_emi_entry_info(emi, len, 0, &e0) == OPENBOF_STATUS_OK);
    CHECK_FAIL(openbof_emi_entry_info(emi, len, 1, &e1) == OPENBOF_STATUS_OK);
    CHECK_FAIL(e0.size == 192 && e0.ram_ptr == UINT32_C(0x80010000) && e0.file_type == 0);
    CHECK_FAIL(e1.size == 256 && e1.ram_ptr == UINT32_C(0x80020000) && e1.file_type == 0);
    CHECK_FAIL(openbof_emi_entry_info(emi, len, 2, &e0) == OPENBOF_STATUS_OUT_OF_RANGE);

    /* Extract entry 0 and verify it matches synthetic.tim byte-for-byte. */
    size_t tim_len = 0;
    tim = read_all(dir, "synthetic.tim", &tim_len);
    CHECK_FAIL(tim != NULL && tim_len == 192);
    size_t written = 0;
    CHECK_FAIL(openbof_emi_extract_entry(emi, len, 0, NULL, 0, &written) == OPENBOF_STATUS_OK && written == 192);
    uint8_t extracted[256];
    CHECK_FAIL(openbof_emi_extract_entry(emi, len, 0, extracted, 191, &written) == OPENBOF_STATUS_BUFFER_TOO_SMALL &&
               written == 192);
    CHECK_FAIL(openbof_emi_extract_entry(emi, len, 0, extracted, 192, &written) == OPENBOF_STATUS_OK && written == 192);
    CHECK_FAIL(memcmp(extracted, tim, tim_len) == 0);
    CHECK_FAIL(openbof_emi_extract_entry(emi, len, 1, extracted, sizeof(extracted), &written) == OPENBOF_STATUS_OK &&
               written == 256);
    CHECK_FAIL(extracted[0] == 0x07 && extracted[1] == 0x14 && extracted[2] == 0x21 && extracted[3] == 0x2E);
    CHECK_FAIL(openbof_emi_extract_entry(emi, len, 2, extracted, sizeof(extracted), &written) ==
               OPENBOF_STATUS_OUT_OF_RANGE);
    rc = 0;

fail:
    free(tim);
    free(emi);
    return rc;
}

static int test_golden_tim(const char* dir) {
    int rc = 1;
    size_t len = 0;
    uint8_t* tim = read_all(dir, "synthetic.tim", &len);
    CHECK_FAIL(tim != NULL);
    CHECK_FAIL(len == 192);
    openbof_tim_info_t tim_info;
    CHECK_FAIL(openbof_tim_inspect(tim, len, &tim_info) == OPENBOF_STATUS_OK);
    CHECK_FAIL(tim_info.mode == OPENBOF_TIM_MODE_INDEXED4);
    CHECK_FAIL(tim_info.flags == 8);
    CHECK_FAIL(tim_info.has_clut == 1);
    CHECK_FAIL(tim_info.clut_width_words == 16 && tim_info.clut_height == 1);
    CHECK_FAIL(tim_info.image_width_words == 4 && tim_info.image_height == 16);
    CHECK_FAIL(tim_info.pixel_width == 16 && tim_info.pixel_height == 16);

    uint32_t w = 0;
    uint32_t h = 0;
    uint8_t rgba[16 * 16 * 4];
    CHECK_FAIL(openbof_tim_decode_rgba8(tim, len, 0, NULL, 0, &w, &h) == OPENBOF_STATUS_OK);
    CHECK_FAIL(w == 16 && h == 16);
    CHECK_FAIL(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba) - 1, &w, &h) ==
               OPENBOF_STATUS_BUFFER_TOO_SMALL);
    CHECK_FAIL(openbof_tim_decode_rgba8(tim, len, 1, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK_FAIL(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_OK);

    /* Verify every pixel matches the 4bpp TIM CLUT words (0x8000..0x800F, STP set -> alpha 0x80). */
    for (size_t i = 0; i < 16U * 16U; ++i) {
        uint8_t packed = tim[64U + i / 2U];
        uint8_t idx = (i % 2U == 0U) ? (packed & 0x0FU) : (uint8_t)(packed >> 4U);
        uint8_t expected_r = (uint8_t)((idx << 3U) | (idx >> 2U));
        CHECK_FAIL(rgba[i * 4U] == expected_r && rgba[i * 4U + 1U] == 0 && rgba[i * 4U + 2U] == 0 &&
                   rgba[i * 4U + 3U] == 0x80);
    }
    rc = 0;

fail:
    free(tim);
    return rc;
}

static int test_golden_vab(const char* dir) {
    int rc = 1;
    size_t vh_len = 0;
    size_t vb_len = 0;
    uint8_t* vh = read_all(dir, "synthetic.vh", &vh_len);
    uint8_t* vb = read_all(dir, "synthetic.vb", &vb_len);
    CHECK_FAIL(vh != NULL && vh_len == 3104);
    CHECK_FAIL(vb != NULL && vb_len == 32);
    openbof_vab_info_t vab_info;
    CHECK_FAIL(openbof_vab_inspect(vh, vh_len, vb, vb_len, &vab_info) == OPENBOF_STATUS_OK);
    CHECK_FAIL(vab_info.version == 7);
    CHECK_FAIL(vab_info.header_bytes == 3104);
    CHECK_FAIL(vab_info.body_bytes == 32);
    CHECK_FAIL(vab_info.program_blocks == 1);
    CHECK_FAIL(vab_info.tone_count == 1);
    CHECK_FAIL(vab_info.sample_count == 1);
    CHECK_FAIL(vab_info.adpcm_frames == 2);
    CHECK_FAIL(openbof_vab_inspect(vh, vh_len, vb, 16, &vab_info) == OPENBOF_STATUS_INVALID_FORMAT);

    uint64_t offset = 1;
    uint32_t bytes = 0;
    CHECK_FAIL(openbof_vab_sample_info(vh, vh_len, vb, vb_len, 0, &offset, &bytes) == OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK_FAIL(openbof_vab_sample_info(vh, vh_len, vb, vb_len, 2, &offset, &bytes) == OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK_FAIL(openbof_vab_sample_info(vh, vh_len, vb, 16, 1, &offset, &bytes) == OPENBOF_STATUS_INVALID_FORMAT);
    CHECK_FAIL(openbof_vab_sample_info(vh, vh_len, vb, vb_len, 1, &offset, &bytes) == OPENBOF_STATUS_OK);
    CHECK_FAIL(offset == 0 && bytes == 32);

    size_t sample_count = 0;
    int16_t pcm[56];
    CHECK_FAIL(openbof_vab_decode_sample_pcm16(vh, vh_len, vb, vb_len, 1, NULL, 0, &sample_count) == OPENBOF_STATUS_OK);
    CHECK_FAIL(sample_count == 56);
    CHECK_FAIL(openbof_vab_decode_sample_pcm16(vh, vh_len, vb, vb_len, 1, pcm, 55, &sample_count) ==
               OPENBOF_STATUS_BUFFER_TOO_SMALL);
    CHECK_FAIL(openbof_vab_decode_sample_pcm16(vh, vh_len, vb, vb_len, 1, pcm, 56, &sample_count) == OPENBOF_STATUS_OK);
    CHECK_FAIL(sample_count == 56);
    for (size_t i = 0; i < 56; ++i) {
        CHECK_FAIL(pcm[i] == 0);
    }
    rc = 0;

fail:
    free(vh);
    free(vb);
    return rc;
}

static int test_golden_fixtures(const char* dir) {
    if (test_golden_memcard(dir) != 0) {
        return 1;
    }
    if (test_golden_emi(dir) != 0) {
        return 1;
    }
    if (test_golden_tim(dir) != 0) {
        return 1;
    }
    return test_golden_vab(dir);
}

int main(void) {
    if (test_abi_and_memcard_roundtrip() != 0 || test_synthetic_codecs() != 0) {
        return 1;
    }
    const char* dir = golden_dir();
    if (!dir) {
        printf("sdk_ffi_c_test: ABI and memcard round-trip PASSED (golden checks skipped; env unset)\n");
        return 0;
    }
    if (test_golden_fixtures(dir) != 0) {
        return 1;
    }
    printf("sdk_ffi_c_test: ABI, memcard round-trip, and golden fixtures PASSED\n");
    return 0;
}
