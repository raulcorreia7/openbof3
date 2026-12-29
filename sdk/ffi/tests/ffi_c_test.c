#include <openbof/ffi.h>

#include "../../abi/game_api_abi.h"
#include "c_test_check.h"

#include <stdlib.h>
#include <string.h>

#ifndef OPENBOF_GOLDEN_DIR_ENV
  #define OPENBOF_GOLDEN_DIR_ENV "OPENBOF_GOLDEN_DIR"
#endif

static uint8_t* ReadAll(const char* dir, const char* name, size_t* out_len) {
    char path[1024];
    const size_t dir_len = strlen(dir);
    const size_t name_len = strlen(name);
    if (dir_len == 0U || name_len == 0U || dir_len + 1U + name_len >= sizeof(path)) return NULL;
    for (size_t i = 0U; i < dir_len; ++i) path[i] = dir[i];
    path[dir_len] = '/';
    for (size_t i = 0U; i < name_len; ++i) path[dir_len + 1U + i] = name[i];
    path[dir_len + 1U + name_len] = '\0';
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    long sz = (fseek(f, 0, SEEK_END) == 0) ? ftell(f) : -1;
    if (sz < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    size_t len = (size_t)sz;
    uint8_t* buf = (uint8_t*)malloc(len > 0 ? len : 1);
    if (!buf || (len > 0 && fread(buf, 1, len, f) != len)) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *out_len = len;
    return buf;
}

static const char* GoldenDir(void) {
    const char* p = getenv("OPENBOF_GOLDEN_DIR");
    if (p && *p) return p;
    p = getenv(OPENBOF_GOLDEN_DIR_ENV);
    return (p && *p) ? p : NULL;
}

static void PutU16(uint8_t* d, uint16_t v) {
    d[0] = (uint8_t)v;
    d[1] = (uint8_t)(v >> 8U);
}
static void PutU32(uint8_t* d, uint32_t v) {
    PutU16(d, (uint16_t)v);
    PutU16(d + 2, (uint16_t)(v >> 16U));
}
static void PutBytes(uint8_t* d, const char* s, size_t len) {
    for (size_t i = 0U; i < len; ++i) d[i] = (uint8_t)s[i];
}

static size_t WriteTimBlock(uint8_t* d, uint16_t w, uint16_t h, const uint16_t* words) {
    size_t n = (size_t)w * (size_t)h;
    uint32_t bytes = (uint32_t)(12U + n * 2U);
    PutU32(d, bytes);
    PutU16(d + 4, 0);
    PutU16(d + 6, 0);
    PutU16(d + 8, w);
    PutU16(d + 10, h);
    for (size_t i = 0; i < n; ++i) PutU16(d + 12 + i * 2, words[i]);
    return (size_t)bytes;
}

static size_t BuildTim(uint8_t* out, uint32_t flags, const uint16_t* clut, uint16_t cw, uint16_t ch,
                       const uint16_t* img, uint16_t iw, uint16_t ih) {
    PutU32(out, UINT32_C(0x10));
    PutU32(out + 4, flags);
    size_t at = 8;
    if ((flags & 8U) != 0U) at += WriteTimBlock(out + at, cw, ch, clut);
    return at + WriteTimBlock(out + at, iw, ih, img);
}

static int TestAbiAndMemcardRoundtrip(void) {
    CHECK_EQ(OPENBOF_FFI_ABI_VERSION, UINT32_C(1));
    CHECK_EQ(openbof_ffi_abi_version(), OPENBOF_FFI_ABI_VERSION);

    int rc = 1;
    uint8_t* card = (uint8_t*)malloc(OPENBOF_MEMCARD_SIZE);
    uint8_t* payload = (uint8_t*)calloc(OPENBOF_MEMCARD_BLOCK_SIZE, 1);
    uint8_t* read_back = (uint8_t*)calloc(OPENBOF_MEMCARD_BLOCK_SIZE, 1);
    CHECK_FAIL(card && payload && read_back);
    CHECK_FAIL_EQ(openbof_memcard_format_blank(card, OPENBOF_MEMCARD_SIZE), OPENBOF_STATUS_OK);

    uint8_t valid = 0;
    uint8_t csum = 0;
    CHECK_FAIL(openbof_memcard_validate(card, OPENBOF_MEMCARD_SIZE, &valid) == OPENBOF_STATUS_OK && valid == 1);
    CHECK_FAIL(openbof_memcard_frame_checksum(card, OPENBOF_MEMCARD_FRAME_SIZE, &csum) == OPENBOF_STATUS_OK &&
               csum == 14);
    CHECK_FAIL(openbof_memcard_frame_checksum(card + OPENBOF_MEMCARD_FRAME_SIZE, OPENBOF_MEMCARD_FRAME_SIZE, &csum) ==
                   OPENBOF_STATUS_OK &&
               csum == 160);

    payload[0] = 0x53;
    payload[OPENBOF_MEMCARD_BLOCK_SIZE - 1] = 0xA5;
    CHECK_FAIL_EQ(openbof_memcard_write_slot(card, OPENBOF_MEMCARD_SIZE, 1, "BASLUS-00422TEST", payload,
                                             OPENBOF_MEMCARD_BLOCK_SIZE),
                  OPENBOF_STATUS_OK);
    CHECK_FAIL(openbof_memcard_validate(card, OPENBOF_MEMCARD_SIZE, &valid) == OPENBOF_STATUS_OK && valid == 1);

    openbof_memcard_slot_info_t info;
    CHECK_FAIL_EQ(
        openbof_memcard_read_slot(card, OPENBOF_MEMCARD_SIZE, 1, &info, read_back, OPENBOF_MEMCARD_BLOCK_SIZE),
        OPENBOF_STATUS_OK);
    CHECK_FAIL(info.occupied == 1 && info.size == OPENBOF_MEMCARD_BLOCK_SIZE && info.next_block == UINT16_C(0xFFFF));
    CHECK_FAIL(strcmp(info.filename, "BASLUS-00422TEST") == 0 &&
               memcmp(read_back, payload, OPENBOF_MEMCARD_BLOCK_SIZE) == 0);

    /* Error mapping & corruption detection. */
    CHECK_FAIL_EQ(openbof_memcard_read_slot(card, OPENBOF_MEMCARD_SIZE, 0, &info, NULL, 0),
                  OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK_FAIL_EQ(openbof_memcard_read_slot(card, OPENBOF_MEMCARD_SIZE, 16, &info, NULL, 0),
                  OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK_FAIL_EQ(openbof_memcard_format_blank(card, 128), OPENBOF_STATUS_INVALID_ARGUMENT);
    CHECK_FAIL_EQ(openbof_tim_inspect(card, 4, NULL), OPENBOF_STATUS_INVALID_ARGUMENT);
    card[0] = 'X';
    CHECK_FAIL(openbof_memcard_validate(card, OPENBOF_MEMCARD_SIZE, &valid) == OPENBOF_STATUS_OK && valid == 0);
    rc = 0;

fail:
    free(read_back);
    free(payload);
    free(card);
    return rc;
}

static int TestSyntheticEmiExtract(void) {
    uint8_t emi[4096] = {0};
    PutU32(emi, 2);
    PutU32(emi + 4, 0);
    PutBytes(emi + 8, "MATH_TBL", 8U);
    PutU32(emi + 16, 16);
    PutU32(emi + 20, UINT32_C(0x80010000));
    PutU32(emi + 32, 0);
    PutU32(emi + 36, UINT32_C(0x80020000));
    for (uint8_t i = 0; i < 16; ++i) emi[2048 + i] = (uint8_t)(0x10U + i);

    size_t written = 999;
    uint8_t out[16] = {0};
    CHECK_EQ(openbof_emi_extract_entry(emi, sizeof(emi), 0, NULL, 1, &written), OPENBOF_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_emi_extract_entry(emi, sizeof(emi), 0, NULL, 0, &written) == OPENBOF_STATUS_OK && written == 16);
    CHECK(openbof_emi_extract_entry(emi, sizeof(emi), 0, out, 15, &written) == OPENBOF_STATUS_BUFFER_TOO_SMALL &&
          written == 16);
    CHECK(openbof_emi_extract_entry(emi, sizeof(emi), 0, out, sizeof(out), &written) == OPENBOF_STATUS_OK &&
          written == 16);
    CHECK_EQ(memcmp(out, emi + 2048, 16), 0);
    CHECK(openbof_emi_extract_entry(emi, sizeof(emi), 1, NULL, 0, &written) == OPENBOF_STATUS_OK && written == 0);
    CHECK(openbof_emi_extract_entry(emi, sizeof(emi), 1, out, 0, &written) == OPENBOF_STATUS_OK && written == 0);
    CHECK_EQ(openbof_emi_extract_entry(emi, sizeof(emi), 2, out, sizeof(out), &written), OPENBOF_STATUS_OUT_OF_RANGE);
    return 0;
}

static int TestSyntheticTim(void) {
    uint16_t clut[32] = {0};
    clut[0] = 0x0000;
    clut[1] = 0x8000;
    clut[2] = 0x001F;
    clut[3] = 0x7FFF;
    clut[16] = 0x03E0;
    clut[17] = 0x7C00;
    clut[18] = 0x8004;
    clut[19] = 0x0001;
    const uint16_t img4[1] = {0x3210};
    uint8_t tim[128];
    uint8_t rgba[16];
    uint32_t w = 0;
    uint32_t h = 0;

    /* 4bpp CLUT rows 0/1, sizing, and missing CLUT error. */
    size_t len = BuildTim(tim, 8U, clut, 16, 2, img4, 1, 1);
    CHECK_EQ(openbof_tim_decode_rgba8(tim, len, 0, NULL, 1, &w, &h), OPENBOF_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, NULL, 0, &w, &h) == OPENBOF_STATUS_OK && w == 4 && h == 1);
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, rgba, 15, &w, &h) == OPENBOF_STATUS_BUFFER_TOO_SMALL && w == 4 &&
          h == 1);
    CHECK_EQ(openbof_tim_decode_rgba8(tim, len, 2, rgba, sizeof(rgba), &w, &h), OPENBOF_STATUS_OUT_OF_RANGE);
    const uint8_t exp0[16] = {0, 0, 0, 0x00, 0, 0, 0, 0x80, 0xFF, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const uint8_t exp1[16] = {0, 0xFF, 0, 0xFF, 0, 0, 0xFF, 0xFF, 33, 0, 0, 0x80, 8, 0, 0, 0xFF};
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_OK &&
          memcmp(rgba, exp0, 16) == 0);
    CHECK(openbof_tim_decode_rgba8(tim, len, 1, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_OK &&
          memcmp(rgba, exp1, 16) == 0);
    len = BuildTim(tim, 0U, NULL, 0, 0, img4, 1, 1);
    CHECK_EQ(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba), &w, &h), OPENBOF_STATUS_OUT_OF_RANGE);

    /* 8bpp valid + OOB CLUT index. */
    const uint16_t clut8[4] = {0x0000, 0x001F, 0x83E0, 0x7C00};
    const uint16_t img8_ok[1] = {0x0201};
    const uint16_t img8_bad[1] = {0x0501};
    const uint8_t exp8[8] = {0xFF, 0, 0, 0xFF, 0, 0xFF, 0, 0x80};
    len = BuildTim(tim, 9U, clut8, 4, 1, img8_ok, 1, 1);
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_OK && w == 2 && h == 1 &&
          memcmp(rgba, exp8, 8) == 0);
    len = BuildTim(tim, 9U, clut8, 4, 1, img8_bad, 1, 1);
    CHECK_EQ(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba), &w, &h), OPENBOF_STATUS_INVALID_FORMAT);

    /* 15bpp and 24bpp direct color + non-multiple-of-3 rejection. */
    const uint16_t img15[4] = {0x0000, 0x8000, 0x801F, 0x7FFF};
    const uint8_t exp15[16] = {0, 0, 0, 0x00, 0, 0, 0, 0x80, 0xFF, 0, 0, 0x80, 0xFF, 0xFF, 0xFF, 0xFF};
    len = BuildTim(tim, 2U, NULL, 0, 0, img15, 4, 1);
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_OK && w == 4 && h == 1 &&
          memcmp(rgba, exp15, 16) == 0);

    const uint16_t img24[3] = {0x2211, 0xAA33, 0xCCBB};
    const uint16_t img24_bad[2] = {0, 0};
    const uint8_t exp24[8] = {0x11, 0x22, 0x33, 0xFF, 0xAA, 0xBB, 0xCC, 0xFF};
    len = BuildTim(tim, 3U, NULL, 0, 0, img24, 3, 1);
    CHECK(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba), &w, &h) == OPENBOF_STATUS_OK && w == 2 && h == 1 &&
          memcmp(rgba, exp24, 8) == 0);
    len = BuildTim(tim, 3U, NULL, 0, 0, img24_bad, 2, 1);
    CHECK_EQ(openbof_tim_decode_rgba8(tim, len, 0, rgba, sizeof(rgba), &w, &h), OPENBOF_STATUS_INVALID_FORMAT);
    return 0;
}

static int TestSyntheticVabDecode(void) {
    uint8_t vh[2592] = {0};
    uint8_t vb[48] = {0};
    PutBytes(vh, "pBAV", 4U);
    PutU32(vh + 4, 7);
    PutU32(vh + 12, (uint32_t)(sizeof(vh) + sizeof(vb)));
    PutU16(vh + 22, 2);
    PutU16(vh + 2082, 2);
    PutU16(vh + 2084, 4);
    vb[0] = 0x18;
    vb[1] = 0x01;
    vb[2] = 0x77; /* filter 1, shift 8 */
    vb[16] = 0x0F;
    vb[18] = 0xF7;
    vb[31] = 0x70; /* filter 0, reserved shift 15 -> 9 */
    vb[32] = 0x60;
    vb[33] = 0x01;
    vb[34] = 0x07; /* filter 6 -> 0, shift 0 */

    uint64_t off = 0;
    uint32_t bytes = 0;
    CHECK_EQ(openbof_vab_sample_info(vh, sizeof(vh), vb, sizeof(vb), 0, &off, &bytes), OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK_EQ(openbof_vab_sample_info(vh, sizeof(vh), vb, sizeof(vb), 3, &off, &bytes), OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK(openbof_vab_sample_info(vh, sizeof(vh), vb, sizeof(vb), 1, &off, &bytes) == OPENBOF_STATUS_OK && off == 0 &&
          bytes == 16);
    CHECK(openbof_vab_sample_info(vh, sizeof(vh), vb, sizeof(vb), 2, &off, &bytes) == OPENBOF_STATUS_OK && off == 16 &&
          bytes == 32);
    CHECK_EQ(openbof_vab_sample_info(vh, sizeof(vh), vb, 32, 2, &off, &bytes), OPENBOF_STATUS_INVALID_FORMAT);

    size_t count = 0;
    int16_t pcm[56];
    CHECK_EQ(openbof_vab_decode_sample_pcm16(vh, sizeof(vh), vb, sizeof(vb), 1, NULL, 1, &count),
             OPENBOF_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_vab_decode_sample_pcm16(vh, sizeof(vh), vb, sizeof(vb), 1, NULL, 0, &count) == OPENBOF_STATUS_OK &&
          count == 28);
    CHECK(openbof_vab_decode_sample_pcm16(vh, sizeof(vh), vb, sizeof(vb), 1, pcm, 27, &count) ==
              OPENBOF_STATUS_BUFFER_TOO_SMALL &&
          count == 28);
    CHECK(openbof_vab_decode_sample_pcm16(vh, sizeof(vh), vb, sizeof(vb), 1, pcm, 28, &count) == OPENBOF_STATUS_OK &&
          count == 28 && pcm[0] == 112 && pcm[1] == 217 && pcm[2] == 203 && pcm[27] == 35);
    CHECK(openbof_vab_decode_sample_pcm16(vh, sizeof(vh), vb, sizeof(vb), 2, pcm, 56, &count) == OPENBOF_STATUS_OK &&
          count == 56 && pcm[0] == 56 && pcm[1] == -8 && pcm[27] == 56 && pcm[28] == 28672);
    return 0;
}

static int TestGoldenFixtures(const char* dir) {
    int rc = 1;
    size_t len = 0;
    size_t tim_len = 0;
    size_t vh_len = 0;
    size_t vb_len = 0;
    uint8_t* blank = ReadAll(dir, "memcard_blank.mcr", &len);
    uint8_t* one_slot = NULL;
    uint8_t* emi = NULL;
    uint8_t* tim = NULL;
    uint8_t* vh = NULL;
    uint8_t* vb = NULL;
    uint8_t valid = 0;
    uint8_t csum = 0;
    openbof_memcard_slot_info_t slot_info;

    /* Memcard goldens. */
    CHECK_FAIL(blank && len == OPENBOF_MEMCARD_SIZE);
    CHECK_FAIL(openbof_memcard_validate(blank, len, &valid) == OPENBOF_STATUS_OK && valid == 1);
    one_slot = ReadAll(dir, "memcard_one_slot.mcr", &len);
    CHECK_FAIL(one_slot && len == OPENBOF_MEMCARD_SIZE);
    CHECK_FAIL(openbof_memcard_validate(one_slot, len, &valid) == OPENBOF_STATUS_OK && valid == 1);
    CHECK_FAIL(openbof_memcard_frame_checksum(one_slot + OPENBOF_MEMCARD_FRAME_SIZE, OPENBOF_MEMCARD_FRAME_SIZE,
                                              &csum) == OPENBOF_STATUS_OK &&
               csum == 100);
    CHECK_FAIL(openbof_memcard_read_slot(one_slot, len, 1, &slot_info, NULL, 0) == OPENBOF_STATUS_OK &&
               slot_info.occupied == 1 && strcmp(slot_info.filename, "BASLUS-00422TEST") == 0);

    /* EMI + TIM goldens. */
    emi = ReadAll(dir, "synthetic.emi", &len);
    tim = ReadAll(dir, "synthetic.tim", &tim_len);
    CHECK_FAIL(emi && len == 6144 && tim && tim_len == 192);
    openbof_emi_info_t ei;
    openbof_emi_entry_info_t e0;
    openbof_emi_entry_info_t e1;
    CHECK_FAIL(openbof_emi_inspect(emi, len, &ei) == OPENBOF_STATUS_OK && ei.version == 0 && ei.entry_count == 2 &&
               ei.sector_size == 2048 && strcmp(ei.magic, "MATH_TBL") == 0);
    CHECK_FAIL(openbof_emi_entry_info(emi, len, 0, &e0) == OPENBOF_STATUS_OK && e0.size == 192 &&
               e0.ram_ptr == UINT32_C(0x80010000) && e0.file_type == 0);
    CHECK_FAIL(openbof_emi_entry_info(emi, len, 1, &e1) == OPENBOF_STATUS_OK && e1.size == 256 &&
               e1.ram_ptr == UINT32_C(0x80020000) && e1.file_type == 0);
    CHECK_FAIL_EQ(openbof_emi_entry_info(emi, len, 2, &e0), OPENBOF_STATUS_OUT_OF_RANGE);

    size_t written = 0;
    uint8_t extracted[256];
    CHECK_FAIL(openbof_emi_extract_entry(emi, len, 0, NULL, 0, &written) == OPENBOF_STATUS_OK && written == 192);
    CHECK_FAIL(openbof_emi_extract_entry(emi, len, 0, extracted, 191, &written) == OPENBOF_STATUS_BUFFER_TOO_SMALL &&
               written == 192);
    CHECK_FAIL(openbof_emi_extract_entry(emi, len, 0, extracted, 192, &written) == OPENBOF_STATUS_OK &&
               written == 192 && memcmp(extracted, tim, tim_len) == 0);
    CHECK_FAIL(openbof_emi_extract_entry(emi, len, 1, extracted, sizeof(extracted), &written) == OPENBOF_STATUS_OK &&
               written == 256 && extracted[0] == 0x07 && extracted[1] == 0x14 && extracted[2] == 0x21 &&
               extracted[3] == 0x2E);
    CHECK_FAIL_EQ(openbof_emi_extract_entry(emi, len, 2, extracted, sizeof(extracted), &written),
                  OPENBOF_STATUS_OUT_OF_RANGE);

    openbof_tim_info_t ti;
    uint32_t w = 0;
    uint32_t h = 0;
    uint8_t rgba[16 * 16 * 4];
    CHECK_FAIL(openbof_tim_inspect(tim, tim_len, &ti) == OPENBOF_STATUS_OK && ti.mode == OPENBOF_TIM_MODE_INDEXED4 &&
               ti.flags == 8 && ti.has_clut == 1 && ti.clut_width_words == 16 && ti.clut_height == 1 &&
               ti.image_width_words == 4 && ti.image_height == 16 && ti.pixel_width == 16 && ti.pixel_height == 16);
    CHECK_FAIL(openbof_tim_decode_rgba8(tim, tim_len, 0, NULL, 0, &w, &h) == OPENBOF_STATUS_OK && w == 16 && h == 16);
    CHECK_FAIL_EQ(openbof_tim_decode_rgba8(tim, tim_len, 0, rgba, sizeof(rgba) - 1, &w, &h),
                  OPENBOF_STATUS_BUFFER_TOO_SMALL);
    CHECK_FAIL_EQ(openbof_tim_decode_rgba8(tim, tim_len, 1, rgba, sizeof(rgba), &w, &h), OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK_FAIL_EQ(openbof_tim_decode_rgba8(tim, tim_len, 0, rgba, sizeof(rgba), &w, &h), OPENBOF_STATUS_OK);
    for (size_t i = 0; i < 256U; ++i) {
        uint8_t idx = (i % 2U == 0U) ? (tim[64U + i / 2U] & 0x0FU) : (uint8_t)(tim[64U + i / 2U] >> 4U);
        uint8_t exp_r = (uint8_t)((idx << 3U) | (idx >> 2U));
        CHECK_FAIL(rgba[i * 4U] == exp_r && rgba[i * 4U + 1U] == 0 && rgba[i * 4U + 2U] == 0 &&
                   rgba[i * 4U + 3U] == 0x80);
    }

    /* VAB golden. */
    vh = ReadAll(dir, "synthetic.vh", &vh_len);
    vb = ReadAll(dir, "synthetic.vb", &vb_len);
    CHECK_FAIL(vh && vh_len == 3104 && vb && vb_len == 32);
    openbof_vab_info_t vi;
    uint64_t off = 1;
    uint32_t bytes = 0;
    size_t sc = 0;
    int16_t pcm[56];
    CHECK_FAIL(openbof_vab_inspect(vh, vh_len, vb, vb_len, &vi) == OPENBOF_STATUS_OK && vi.version == 7 &&
               vi.header_bytes == 3104 && vi.body_bytes == 32 && vi.program_blocks == 1 && vi.tone_count == 1 &&
               vi.sample_count == 1 && vi.adpcm_frames == 2);
    CHECK_FAIL_EQ(openbof_vab_inspect(vh, vh_len, vb, 16, &vi), OPENBOF_STATUS_INVALID_FORMAT);
    CHECK_FAIL_EQ(openbof_vab_sample_info(vh, vh_len, vb, vb_len, 0, &off, &bytes), OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK_FAIL_EQ(openbof_vab_sample_info(vh, vh_len, vb, vb_len, 2, &off, &bytes), OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK_FAIL_EQ(openbof_vab_sample_info(vh, vh_len, vb, 16, 1, &off, &bytes), OPENBOF_STATUS_INVALID_FORMAT);
    CHECK_FAIL(openbof_vab_sample_info(vh, vh_len, vb, vb_len, 1, &off, &bytes) == OPENBOF_STATUS_OK && off == 0 &&
               bytes == 32);
    CHECK_FAIL(openbof_vab_decode_sample_pcm16(vh, vh_len, vb, vb_len, 1, NULL, 0, &sc) == OPENBOF_STATUS_OK &&
               sc == 56);
    CHECK_FAIL_EQ(openbof_vab_decode_sample_pcm16(vh, vh_len, vb, vb_len, 1, pcm, 55, &sc),
                  OPENBOF_STATUS_BUFFER_TOO_SMALL);
    CHECK_FAIL(openbof_vab_decode_sample_pcm16(vh, vh_len, vb, vb_len, 1, pcm, 56, &sc) == OPENBOF_STATUS_OK &&
               sc == 56);
    for (size_t i = 0; i < 56; ++i) CHECK_FAIL_EQ(pcm[i], 0);
    rc = 0;

fail:
    free(vb);
    free(vh);
    free(tim);
    free(emi);
    free(one_slot);
    free(blank);
    return rc;
}

static bool StubSubmitDrawMeta(void* host, const EngineDrawMeta* items, size_t count) {
    (void)host;
    (void)items;
    (void)count;
    return true;
}

static int TestDrawMetaAbiC11(void) {
    EngineDrawMeta meta = {0};
    meta.struct_size = (uint32_t)sizeof(EngineDrawMeta);
    meta.draw_id = UINT64_C(0x123456789ABCDEF0);
    meta.render_class = (uint8_t)ENGINE_RENDER_CLASS_ACTOR;
    meta.flags = (uint8_t)(ENGINE_DRAW_META_FLAG_NO_BLOOM | ENGINE_DRAW_META_FLAG_GROUNDED);
    meta.reserved = 0u;
    meta.support_y = 2.5f;
    meta.normal_tex_id = 10u;
    meta.orm_tex_id = 11u;
    meta.emissive_tex_id = 12u;

    CHECK_EQ(meta.render_class, UINT8_C(3));
    CHECK_EQ(meta.flags, UINT8_C(3));
    CHECK(offsetof(EngineRender, submit_draw_meta) >=
          offsetof(EngineRender, capture_backdrop) + sizeof(((EngineRender*)0)->capture_backdrop));

    EngineRender render = {0};
    render.abi_version = ENGINE_CONTRACT_ABI_VERSION;
    render.struct_size = (uint32_t)sizeof(EngineRender);
    render.submit_draw_meta = &StubSubmitDrawMeta;

    int dummy_host = 1;
    EngineServices svc = {0};
    svc.abi_version = ENGINE_CONTRACT_ABI_VERSION;
    svc.struct_size = (uint32_t)sizeof(EngineServices);
    svc.capability_flags = ENGINE_SERVICE_CAP_RENDER;
    svc.host = &dummy_host;
    svc.render = &render;

    CHECK(engine_supports_render(&svc));
    CHECK(engine_supports_draw_meta(&svc));

    /* Backward compatibility: older EngineRender without submit_draw_meta or with NULL callback. */
    EngineRender old_render = render;
    old_render.struct_size = (uint32_t)offsetof(EngineRender, submit_draw_meta);
    svc.render = &old_render;
    CHECK(engine_supports_render(&svc));
    CHECK(!engine_supports_draw_meta(&svc));

    EngineRender null_cb_render = render;
    null_cb_render.submit_draw_meta = NULL;
    svc.render = &null_cb_render;
    CHECK(engine_supports_render(&svc));
    CHECK(!engine_supports_draw_meta(&svc));
    return 0;
}

int main(void) {
    if (TestAbiAndMemcardRoundtrip() || TestSyntheticEmiExtract() || TestSyntheticTim() || TestSyntheticVabDecode() ||
        TestDrawMetaAbiC11())
        return 1;
    const char* dir = GoldenDir();
    if (!dir) {
        (void)puts("sdk_ffi_c_test: ABI and memcard round-trip PASSED (golden checks skipped; env unset)");
        return 0;
    }
    if (TestGoldenFixtures(dir)) return 1;
    (void)puts("sdk_ffi_c_test: ABI, memcard round-trip, and golden fixtures PASSED");
    return 0;
}
