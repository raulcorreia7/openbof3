#include <openbof/ffi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef OPENBOF_GOLDEN_DIR_ENV
#define OPENBOF_GOLDEN_DIR_ENV "OPENBOF_GOLDEN_DIR"
#endif

#define CHECK(expr)                                                                                                    \
    do {                                                                                                               \
        if (!(expr)) {                                                                                                 \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);                                            \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

static uint8_t* read_all(const char* dir, const char* name, size_t* out_len) {
    char path[1024];
    int written = snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (written <= 0 || (size_t)written >= sizeof(path)) {
        return NULL;
    }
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

static int test_abi_and_memcard_roundtrip(void) {
    CHECK(openbof_ffi_abi_version() == OPENBOF_FFI_ABI_VERSION);

    uint8_t* card = (uint8_t*)malloc(OPENBOF_MEMCARD_SIZE);
    uint8_t* payload = (uint8_t*)calloc(OPENBOF_MEMCARD_BLOCK_SIZE, 1);
    uint8_t* read_back = (uint8_t*)calloc(OPENBOF_MEMCARD_BLOCK_SIZE, 1);
    CHECK(card != NULL && payload != NULL && read_back != NULL);

    CHECK(openbof_memcard_format_blank(card, OPENBOF_MEMCARD_SIZE) == OPENBOF_STATUS_OK);

    uint8_t valid = 0;
    CHECK(openbof_memcard_validate(card, OPENBOF_MEMCARD_SIZE, &valid) == OPENBOF_STATUS_OK);
    CHECK(valid == 1);

    uint8_t csum = 0;
    CHECK(openbof_memcard_frame_checksum(card, OPENBOF_MEMCARD_FRAME_SIZE, &csum) == OPENBOF_STATUS_OK);
    CHECK(csum == 14);
    CHECK(openbof_memcard_frame_checksum(card + OPENBOF_MEMCARD_FRAME_SIZE, OPENBOF_MEMCARD_FRAME_SIZE, &csum) ==
          OPENBOF_STATUS_OK);
    CHECK(csum == 160);

    payload[0] = 0x53;
    payload[OPENBOF_MEMCARD_BLOCK_SIZE - 1] = 0xA5;
    CHECK(openbof_memcard_write_slot(card, OPENBOF_MEMCARD_SIZE, 1, "BASLUS-00422TEST", payload,
                                     OPENBOF_MEMCARD_BLOCK_SIZE) == OPENBOF_STATUS_OK);
    CHECK(openbof_memcard_validate(card, OPENBOF_MEMCARD_SIZE, &valid) == OPENBOF_STATUS_OK);
    CHECK(valid == 1);

    openbof_memcard_slot_info_t info;
    CHECK(openbof_memcard_read_slot(card, OPENBOF_MEMCARD_SIZE, 1, &info, read_back, OPENBOF_MEMCARD_BLOCK_SIZE) ==
          OPENBOF_STATUS_OK);
    CHECK(info.occupied == 1);
    CHECK(info.size == OPENBOF_MEMCARD_BLOCK_SIZE);
    CHECK(info.next_block == UINT16_C(0xFFFF));
    CHECK(strcmp(info.filename, "BASLUS-00422TEST") == 0);
    CHECK(memcmp(read_back, payload, OPENBOF_MEMCARD_BLOCK_SIZE) == 0);

    /* Error mapping checks. */
    CHECK(openbof_memcard_read_slot(card, OPENBOF_MEMCARD_SIZE, 0, &info, NULL, 0) == OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK(openbof_memcard_read_slot(card, OPENBOF_MEMCARD_SIZE, 16, &info, NULL, 0) == OPENBOF_STATUS_OUT_OF_RANGE);
    CHECK(openbof_memcard_format_blank(card, 128) == OPENBOF_STATUS_INVALID_ARGUMENT);
    CHECK(openbof_tim_inspect(card, 4, NULL) == OPENBOF_STATUS_INVALID_ARGUMENT);

    card[0] = 'X';
    CHECK(openbof_memcard_validate(card, OPENBOF_MEMCARD_SIZE, &valid) == OPENBOF_STATUS_OK);
    CHECK(valid == 0);

    free(read_back);
    free(payload);
    free(card);
    return 0;
}

static int test_golden_memcard(const char* dir) {
    size_t len = 0;
    uint8_t* blank = read_all(dir, "memcard_blank.mcr", &len);
    CHECK(blank != NULL);
    CHECK(len == OPENBOF_MEMCARD_SIZE);
    uint8_t valid = 0;
    CHECK(openbof_memcard_validate(blank, len, &valid) == OPENBOF_STATUS_OK);
    CHECK(valid == 1);
    free(blank);

    uint8_t* one_slot = read_all(dir, "memcard_one_slot.mcr", &len);
    CHECK(one_slot != NULL);
    CHECK(len == OPENBOF_MEMCARD_SIZE);
    CHECK(openbof_memcard_validate(one_slot, len, &valid) == OPENBOF_STATUS_OK);
    CHECK(valid == 1);
    uint8_t frame1_csum = 0;
    CHECK(openbof_memcard_frame_checksum(one_slot + OPENBOF_MEMCARD_FRAME_SIZE, OPENBOF_MEMCARD_FRAME_SIZE,
                                         &frame1_csum) == OPENBOF_STATUS_OK);
    CHECK(frame1_csum == 100);
    openbof_memcard_slot_info_t slot_info;
    CHECK(openbof_memcard_read_slot(one_slot, len, 1, &slot_info, NULL, 0) == OPENBOF_STATUS_OK);
    CHECK(slot_info.occupied == 1);
    CHECK(strcmp(slot_info.filename, "BASLUS-00422TEST") == 0);
    free(one_slot);
    return 0;
}

static int test_golden_emi(const char* dir) {
    size_t len = 0;
    uint8_t* emi = read_all(dir, "synthetic.emi", &len);
    CHECK(emi != NULL);
    CHECK(len == 6144);
    openbof_emi_info_t emi_info;
    CHECK(openbof_emi_inspect(emi, len, &emi_info) == OPENBOF_STATUS_OK);
    CHECK(emi_info.version == 0);
    CHECK(emi_info.entry_count == 2);
    CHECK(emi_info.sector_size == 2048);
    CHECK(strcmp(emi_info.magic, "MATH_TBL") == 0);
    openbof_emi_entry_info_t e0;
    openbof_emi_entry_info_t e1;
    CHECK(openbof_emi_entry_info(emi, len, 0, &e0) == OPENBOF_STATUS_OK);
    CHECK(openbof_emi_entry_info(emi, len, 1, &e1) == OPENBOF_STATUS_OK);
    CHECK(e0.size == 192 && e0.ram_ptr == UINT32_C(0x80010000) && e0.file_type == 0);
    CHECK(e1.size == 256 && e1.ram_ptr == UINT32_C(0x80020000) && e1.file_type == 0);
    CHECK(openbof_emi_entry_info(emi, len, 2, &e0) == OPENBOF_STATUS_OUT_OF_RANGE);
    free(emi);
    return 0;
}

static int test_golden_tim(const char* dir) {
    size_t len = 0;
    uint8_t* tim = read_all(dir, "synthetic.tim", &len);
    CHECK(tim != NULL);
    CHECK(len == 192);
    openbof_tim_info_t tim_info;
    CHECK(openbof_tim_inspect(tim, len, &tim_info) == OPENBOF_STATUS_OK);
    CHECK(tim_info.mode == OPENBOF_TIM_MODE_INDEXED4);
    CHECK(tim_info.flags == 8);
    CHECK(tim_info.has_clut == 1);
    CHECK(tim_info.clut_width_words == 16 && tim_info.clut_height == 1);
    CHECK(tim_info.image_width_words == 4 && tim_info.image_height == 16);
    CHECK(tim_info.pixel_width == 16 && tim_info.pixel_height == 16);
    free(tim);
    return 0;
}

static int test_golden_vab(const char* dir) {
    size_t vh_len = 0;
    size_t vb_len = 0;
    uint8_t* vh = read_all(dir, "synthetic.vh", &vh_len);
    uint8_t* vb = read_all(dir, "synthetic.vb", &vb_len);
    CHECK(vh != NULL && vh_len == 3104);
    CHECK(vb != NULL && vb_len == 32);
    openbof_vab_info_t vab_info;
    CHECK(openbof_vab_inspect(vh, vh_len, vb, vb_len, &vab_info) == OPENBOF_STATUS_OK);
    CHECK(vab_info.version == 7);
    CHECK(vab_info.header_bytes == 3104);
    CHECK(vab_info.body_bytes == 32);
    CHECK(vab_info.program_blocks == 1);
    CHECK(vab_info.tone_count == 1);
    CHECK(vab_info.sample_count == 1);
    CHECK(vab_info.adpcm_frames == 2);
    CHECK(openbof_vab_inspect(vh, vh_len, vb, 16, &vab_info) == OPENBOF_STATUS_INVALID_FORMAT);
    free(vh);
    free(vb);
    return 0;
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
    if (test_abi_and_memcard_roundtrip() != 0) {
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
