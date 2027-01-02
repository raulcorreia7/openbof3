#include <bof3/psx/codecs.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK_ASSERT(cond)                                                                                             \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            (void)fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                      \
            abort();                                                                                                   \
        }                                                                                                              \
    } while (0)

static bof3_str_view_t make_str(const char* s) {
    bof3_str_view_t v;
    v.data = s;
    v.size = strlen(s);
    return v;
}

typedef struct mem_src {
    const uint8_t* data;
    size_t size;
} mem_src_t;

static bof3_status_t BOF3_ABI_CALL mem_read(void* ctx, uint64_t off, uint8_t* out, size_t sz, size_t* read_out) {
    const mem_src_t* s = (const mem_src_t*)ctx;
    if (off > (uint64_t)s->size) return BOF3_STATUS_INVALID_ARGUMENT;
    size_t avail = s->size - (size_t)off;
    size_t take = sz < avail ? sz : avail;
    if (take > 0U) memcpy(out, s->data + (size_t)off, take);
    *read_out = take;
    return BOF3_STATUS_OK;
}

static void put_u16_le(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8U) & 0xFFU);
}

static void put_u32_le(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8U) & 0xFFU);
    p[2] = (uint8_t)((v >> 16U) & 0xFFU);
    p[3] = (uint8_t)((v >> 24U) & 0xFFU);
}

static void put_both_u32(uint8_t* p, uint32_t v) {
    put_u32_le(p, v);
    p[4] = (uint8_t)((v >> 24U) & 0xFFU);
    p[5] = (uint8_t)((v >> 16U) & 0xFFU);
    p[6] = (uint8_t)((v >> 8U) & 0xFFU);
    p[7] = (uint8_t)(v & 0xFFU);
}

static void put_dir_rec(uint8_t* dst, uint32_t lba, uint32_t size, uint8_t flags, const char* name, uint8_t nlen) {
    uint8_t len = (uint8_t)(33U + nlen + ((nlen % 2U == 0U) ? 1U : 0U));
    dst[0] = len;
    put_both_u32(dst + 2U, lba);
    put_both_u32(dst + 10U, size);
    dst[25] = flags;
    dst[32] = nlen;
    memcpy(dst + 33U, name, nlen);
}

static void test_cdrom(void) {
    const size_t sectors = 20U;
    uint8_t* iso = (uint8_t*)calloc(sectors, 2048U);
    CHECK_ASSERT(iso != NULL);

    uint8_t* pvd = iso + 16U * 2048U;
    pvd[0] = 1U;
    memcpy(pvd + 1U, "CD001", 5U);
    pvd[6] = 1U;
    memset(pvd + 40U, ' ', 32U);
    memcpy(pvd + 40U, "TESTDISC", 8U);
    put_both_u32(pvd + 80U, (uint32_t)sectors);
    put_dir_rec(pvd + 156U, 18U, 2048U, 0x02U, "\0", 1U);

    uint8_t* root = iso + 18U * 2048U;
    put_dir_rec(root, 18U, 2048U, 0x02U, "\0", 1U);
    put_dir_rec(root + 34U, 18U, 2048U, 0x02U, "\1", 1U);
    put_dir_rec(root + 68U, 19U, 11U, 0x00U, "HELLO.BIN;1", 11U);
    memcpy(iso + 19U * 2048U, "hello cdrom", 11U);

    bof3_sector_layout_t layout = BOF3_SECTOR_LAYOUT_UNKNOWN;
    CHECK_ASSERT(bof3_cdrom_detect_layout((bof3_bytes_view_t){iso, sectors * 2048U}, &layout) == BOF3_STATUS_OK);
    CHECK_ASSERT(layout == BOF3_SECTOR_LAYOUT_ISO_2048);

    mem_src_t src = {iso, sectors * 2048U};
    bof3_cdrom_open_options_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(opts));
    opts.source.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(opts.source));
    opts.source.total_size = (uint64_t)(sectors * 2048U);
    opts.source.userdata = &src;
    opts.source.read_at = mem_read;

    bof3_cdrom_reader_t* reader = NULL;
    CHECK_ASSERT(bof3_cdrom_open(&opts, &reader) == BOF3_STATUS_OK);
    bof3_cdrom_info_t info;
    memset(&info, 0, sizeof(info));
    info.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(info));
    CHECK_ASSERT(bof3_cdrom_get_info(reader, &info) == BOF3_STATUS_OK);
    CHECK_ASSERT(info.layout == BOF3_SECTOR_LAYOUT_ISO_2048 && info.file_count == 1U);
    CHECK_ASSERT(strcmp(info.volume_id, "TESTDISC") == 0);
    uint32_t fcount = 0U;
    CHECK_ASSERT(bof3_cdrom_file_count(reader, &fcount) == BOF3_STATUS_OK && fcount == 1U);
    uint8_t sec_buf[2048];
    size_t sec_n = 0U;
    CHECK_ASSERT(bof3_cdrom_read_sectors(reader, 19U, 1U, (bof3_mut_bytes_view_t){sec_buf, sizeof(sec_buf)}, &sec_n) ==
                 BOF3_STATUS_OK);
    CHECK_ASSERT(sec_n == 2048U && memcmp(sec_buf, "hello cdrom", 11U) == 0);

    uint32_t idx = 0U;
    bof3_cdrom_entry_t entry;
    memset(&entry, 0, sizeof(entry));
    entry.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(entry));
    CHECK_ASSERT(bof3_cdrom_find_file(reader, make_str("/HELLO.BIN;1"), &idx, &entry) == BOF3_STATUS_OK);
    uint8_t buf[32];
    size_t read_n = 0U;
    bof3_mut_bytes_view_t dst = {buf, sizeof(buf)};
    CHECK_ASSERT(bof3_cdrom_read_file_range(reader, idx, 0U, dst, &read_n) == BOF3_STATUS_OK);
    CHECK_ASSERT(read_n == 11U && memcmp(buf, "hello cdrom", 11U) == 0);
    bof3_cdrom_close(reader);
    free(iso);
}

static void test_emi_lz77_lzss(void) {
    uint8_t emi[4096];
    memset(emi, 0, sizeof(emi));
    put_u32_le(emi + 0U, 1U);
    put_u32_le(emi + 4U, 1U);
    memcpy(emi + 8U, "MATH_TBL", 8U);
    put_u32_le(emi + 16U, 12U);
    put_u32_le(emi + 20U, 0x80010000U);
    put_u32_le(emi + 24U, 0x41424344U);
    memcpy(emi + 2048U, "DCBA_payload", 12U);

    bof3_emi_info_t info;
    memset(&info, 0, sizeof(info));
    info.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(info));
    CHECK_ASSERT(bof3_emi_inspect((bof3_bytes_view_t){emi, sizeof(emi)}, &info) == BOF3_STATUS_OK);
    CHECK_ASSERT(info.entry_count == 1U && info.total_bytes == 4096U);
    bof3_emi_entry_t einfo;
    memset(&einfo, 0, sizeof(einfo));
    einfo.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(einfo));
    CHECK_ASSERT(bof3_emi_entry_info((bof3_bytes_view_t){emi, sizeof(emi)}, 0U, &einfo) == BOF3_STATUS_OK);
    CHECK_ASSERT(einfo.size_bytes == 12U && einfo.load_addr == 0x80010000U);

    uint8_t payload[16];
    size_t req = 0U;
    bof3_mut_bytes_view_t dst = {payload, sizeof(payload)};
    CHECK_ASSERT(bof3_emi_extract_entry((bof3_bytes_view_t){emi, sizeof(emi)}, 0U, dst, &req) == BOF3_STATUS_OK);
    CHECK_ASSERT(req == 12U && memcmp(payload, "DCBA_payload", 12U) == 0);

    const char* rep_data = "REPLACED_DATA_PAYLOAD";
    bof3_emi_replacement_t rep;
    memset(&rep, 0, sizeof(rep));
    rep.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(rep));
    rep.index = 0U;
    rep.payload = (bof3_bytes_view_t){(const uint8_t*)rep_data, strlen(rep_data)};
    uint8_t rebuilt[4096];
    bof3_mut_bytes_view_t rb = {rebuilt, sizeof(rebuilt)};
    CHECK_ASSERT(bof3_emi_rebuild((bof3_bytes_view_t){emi, sizeof(emi)}, &rep, 1U, rb, &req) == BOF3_STATUS_OK);
    uint8_t extracted[32];
    bof3_mut_bytes_view_t ex = {extracted, sizeof(extracted)};
    CHECK_ASSERT(bof3_emi_extract_entry((bof3_bytes_view_t){rebuilt, req}, 0U, ex, &req) == BOF3_STATUS_OK);
    CHECK_ASSERT(req == strlen(rep_data) && memcmp(extracted, rep_data, req) == 0);

    const char* sample = "ABCABCABCABC_HELLO_HELLO_HELLO_1234567890_ABCABCABCABC";
    size_t slen = strlen(sample);
    uint8_t enc[256];
    uint8_t dec[256];
    size_t elen = 0U;
    size_t dlen = 0U;
    bof3_mut_bytes_view_t scratch = {NULL, 0U};
    bof3_mut_bytes_view_t ev = {enc, sizeof(enc)};
    bof3_mut_bytes_view_t dv = {dec, sizeof(dec)};
    CHECK_ASSERT(bof3_lz77_encode((bof3_bytes_view_t){(const uint8_t*)sample, slen}, scratch, ev, &elen) ==
                 BOF3_STATUS_OK);
    CHECK_ASSERT(bof3_lz77_decode((bof3_bytes_view_t){enc, elen}, dv, &dlen) == BOF3_STATUS_OK);
    CHECK_ASSERT(dlen == slen && memcmp(dec, sample, slen) == 0);

    CHECK_ASSERT(bof3_lzss_encode((bof3_bytes_view_t){(const uint8_t*)sample, slen}, scratch, ev, &elen) ==
                 BOF3_STATUS_OK);
    CHECK_ASSERT(bof3_lzss_decode((bof3_bytes_view_t){enc, elen}, dv, &dlen) == BOF3_STATUS_OK);
    CHECK_ASSERT(dlen == slen && memcmp(dec, sample, slen) == 0);
}

static void test_tim_and_clut(void) {
    const uint16_t pixels[4] = {0x001FU, 0x03E0U, 0x7C00U, 0x801FU};
    bof3_tim_encode_options_t eopts;
    memset(&eopts, 0, sizeof(eopts));
    eopts.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(eopts));
    eopts.mode = BOF3_TIM_MODE_16BPP;
    eopts.width = 2U;
    eopts.height = 2U;

    uint8_t tim[64];
    size_t tim_len = 0U;
    bof3_mut_bytes_view_t tv = {tim, sizeof(tim)};
    CHECK_ASSERT(bof3_tim_encode(&eopts, (bof3_bytes_view_t){(const uint8_t*)pixels, sizeof(pixels)},
                                 (bof3_bytes_view_t){NULL, 0U}, tv, &tim_len) == BOF3_STATUS_OK);

    bof3_tim_info_t info;
    memset(&info, 0, sizeof(info));
    info.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(info));
    CHECK_ASSERT(bof3_tim_inspect((bof3_bytes_view_t){tim, tim_len}, &info) == BOF3_STATUS_OK);
    CHECK_ASSERT(info.mode == BOF3_TIM_MODE_16BPP && info.width == 2U && info.height == 2U);

    uint8_t rgba[16];
    size_t req = 0U;
    bof3_mut_bytes_view_t rv = {rgba, sizeof(rgba)};
    bof3_tim_decode_options_t dopts;
    memset(&dopts, 0, sizeof(dopts));
    dopts.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(dopts));
    dopts.flags = BOF3_TIM_DECODE_FLAG_STP_ALPHA;
    CHECK_ASSERT(bof3_tim_decode_rgba8((bof3_bytes_view_t){tim, tim_len}, &dopts, rv, &req) == BOF3_STATUS_OK);
    CHECK_ASSERT(rgba[0] == 255U && rgba[1] == 0U && rgba[15] == 128U);

    /* Erroneous 0x10 CF bit must be rejected; canonical spec uses 0x08/0x07. */
    uint8_t bad_tim[64];
    memcpy(bad_tim, tim, tim_len);
    bad_tim[4] = 0x10U;
    CHECK_ASSERT(bof3_tim_inspect((bof3_bytes_view_t){bad_tim, tim_len}, &info) == BOF3_STATUS_CORRUPT_DATA);

    uint8_t clut_rgba[16];
    bof3_mut_bytes_view_t cv = {clut_rgba, sizeof(clut_rgba)};
    CHECK_ASSERT(bof3_clut_decode_rgba8((bof3_bytes_view_t){(const uint8_t*)pixels, sizeof(pixels)},
                                        BOF3_TIM_DECODE_FLAG_STP_ALPHA, cv, &req) == BOF3_STATUS_OK);
    CHECK_ASSERT(clut_rgba[4] == 0U && clut_rgba[5] == 255U && clut_rgba[15] == 128U);
}

static void test_audio(void) {
    int16_t pcm_in[BOF3_ADPCM_BLOCK_SAMPLES];
    for (int i = 0; i < (int)BOF3_ADPCM_BLOCK_SAMPLES; ++i) pcm_in[i] = (int16_t)(i * 256);
    bof3_adpcm_state_t enc_st = {{0, 0}, 0};
    bof3_adpcm_state_t dec_st = {{0, 0}, 0};
    uint8_t blk[BOF3_ADPCM_BLOCK_BYTES];
    int16_t pcm_out[BOF3_ADPCM_BLOCK_SAMPLES];
    uint8_t flags = 0U;
    CHECK_ASSERT(bof3_adpcm_encode_block(&enc_st, pcm_in, 0x02U, blk) == BOF3_STATUS_OK);
    CHECK_ASSERT(bof3_adpcm_decode_block(&dec_st, blk, pcm_out, &flags) == BOF3_STATUS_OK);
    CHECK_ASSERT(flags == 0x02U);

    uint8_t xa[2336];
    memset(xa, 0, sizeof(xa));
    xa[0] = 1U;
    xa[1] = 2U;
    xa[2] = 0x24U;
    xa[3] = 0x01U;
    memcpy(xa + 4U, xa, 4U);
    bof3_xa_header_t xhdr;
    memset(&xhdr, 0, sizeof(xhdr));
    xhdr.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(xhdr));
    CHECK_ASSERT(bof3_xa_parse_header((bof3_bytes_view_t){xa, sizeof(xa)}, &xhdr) == BOF3_STATUS_OK);
    CHECK_ASSERT(xhdr.sample_rate_hz == 37800U && xhdr.channels == 2U && xhdr.bits_per_sample == 4U);
    bof3_xa_state_t xa_st;
    memset(&xa_st, 0, sizeof(xa_st));
    int16_t xa_pcm[4032];
    size_t xa_frames = 0U;
    CHECK_ASSERT(bof3_xa_decode_sector(&xa_st, (bof3_bytes_view_t){xa, sizeof(xa)}, xa_pcm, 4032U, &xa_frames) ==
                 BOF3_STATUS_OK);
    CHECK_ASSERT(xa_frames > 0U);

    uint8_t* vh = (uint8_t*)calloc(1U, 3104U);
    uint8_t vb[16];
    memset(vb, 0, sizeof(vb));
    CHECK_ASSERT(vh != NULL);
    put_u32_le(vh + 0U, 0x56414270U);
    put_u32_le(vh + 4U, 7U);
    put_u32_le(vh + 12U, 3120U);
    put_u16_le(vh + 18U, 1U);
    put_u16_le(vh + 20U, 1U);
    put_u16_le(vh + 22U, 1U);
    vh[32] = 1U;
    put_u16_le(vh + 2594U, 2U);
    bof3_vab_bank_view_t bank = {{vh, 3104U}, {vb, sizeof(vb)}};
    bof3_vab_info_t vinfo;
    memset(&vinfo, 0, sizeof(vinfo));
    vinfo.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(vinfo));
    CHECK_ASSERT(bof3_vab_inspect(bank, &vinfo) == BOF3_STATUS_OK);
    CHECK_ASSERT(vinfo.program_count == 1U && vinfo.sample_count == 1U);
    bof3_vab_sample_info_t vsinfo;
    memset(&vsinfo, 0, sizeof(vsinfo));
    vsinfo.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(vsinfo));
    CHECK_ASSERT(bof3_vab_get_sample_info(bank, 1U, &vsinfo) == BOF3_STATUS_OK);
    CHECK_ASSERT(vsinfo.size_bytes == 16U && vsinfo.sample_count == BOF3_ADPCM_BLOCK_SAMPLES);
    int16_t vpcm[BOF3_ADPCM_BLOCK_SAMPLES];
    size_t vreq = 0U;
    bof3_pcm16_mut_view_t vout = {vpcm, BOF3_ADPCM_BLOCK_SAMPLES};
    CHECK_ASSERT(bof3_vab_decode_sample_pcm16(bank, 1U, vout, &vreq) == BOF3_STATUS_OK);
    CHECK_ASSERT(vreq == BOF3_ADPCM_BLOCK_SAMPLES);
    free(vh);

    uint8_t sep[22];
    memset(sep, 0, sizeof(sep));
    put_u32_le(sep, 0x53455170U);
    sep[6] = 0U;
    sep[7] = 1U;
    sep[8] = 1U;
    sep[9] = 0xE0U;
    sep[10] = 0x07U;
    sep[11] = 0xA1U;
    sep[12] = 0x20U;
    sep[13] = 4U;
    sep[14] = 4U;
    sep[18] = 3U;
    sep[19] = 0xFFU;
    sep[20] = 0x2FU;
    sep[21] = 0x00U;
    bof3_sep_info_t sinfo;
    memset(&sinfo, 0, sizeof(sinfo));
    sinfo.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(sinfo));
    CHECK_ASSERT(bof3_sep_inspect((bof3_bytes_view_t){sep, sizeof(sep)}, &sinfo) == BOF3_STATUS_OK);
    CHECK_ASSERT(sinfo.sequence_count == 1U);
    bof3_sep_sequence_info_t sqinfo;
    memset(&sqinfo, 0, sizeof(sqinfo));
    sqinfo.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(sqinfo));
    CHECK_ASSERT(bof3_sep_get_sequence_info((bof3_bytes_view_t){sep, sizeof(sep)}, 0U, &sqinfo) == BOF3_STATUS_OK);
    CHECK_ASSERT(sqinfo.ticks_per_quarter == 480U && sqinfo.size_bytes == 3U);
    uint8_t midi[64];
    size_t midi_len = 0U;
    bof3_mut_bytes_view_t mv = {midi, sizeof(midi)};
    CHECK_ASSERT(bof3_sep_to_midi((bof3_bytes_view_t){sep, sizeof(sep)}, 0U, mv, &midi_len) == BOF3_STATUS_OK);
    CHECK_ASSERT(memcmp(midi, "MThd", 4U) == 0 && memcmp(midi + 14U, "MTrk", 4U) == 0);

    uint8_t str_sec[2336];
    memset(str_sec, 0, sizeof(str_sec));
    put_u32_le(str_sec + 8U, 0x80010160U);
    put_u16_le(str_sec + 12U, 0U);
    put_u16_le(str_sec + 14U, 4U);
    put_u32_le(str_sec + 16U, 9U);
    bof3_str_sector_info_t stinfo;
    memset(&stinfo, 0, sizeof(stinfo));
    stinfo.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(stinfo));
    CHECK_ASSERT(bof3_str_inspect_sector((bof3_bytes_view_t){str_sec, sizeof(str_sec)}, &stinfo) == BOF3_STATUS_OK);
    CHECK_ASSERT(stinfo.kind_flags == BOF3_STR_SECTOR_VIDEO && stinfo.frame_number == 9U);
}

static void test_memcard_and_text(void) {
    uint8_t* card = (uint8_t*)calloc(1U, BOF3_MEMCARD_IMAGE_BYTES);
    CHECK_ASSERT(card != NULL);
    bof3_mut_bytes_view_t cv = {card, BOF3_MEMCARD_IMAGE_BYTES};
    CHECK_ASSERT(bof3_memcard_format_blank(cv) == BOF3_STATUS_OK);

    bof3_memcard_info_t minfo;
    memset(&minfo, 0, sizeof(minfo));
    minfo.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(minfo));
    CHECK_ASSERT(bof3_memcard_validate((bof3_bytes_view_t){card, BOF3_MEMCARD_IMAGE_BYTES}, &minfo) == BOF3_STATUS_OK);
    CHECK_ASSERT(minfo.free_slots == 15U && minfo.save_count == 0U);
    bof3_memcard_info_t dinfo;
    memset(&dinfo, 0, sizeof(dinfo));
    dinfo.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(dinfo));
    CHECK_ASSERT(bof3_memcard_detect_format((bof3_bytes_view_t){card, BOF3_MEMCARD_IMAGE_BYTES}, &dinfo) ==
                 BOF3_STATUS_OK);
    CHECK_ASSERT(dinfo.format == BOF3_MEMCARD_FORMAT_RAW_MCR);
    uint8_t csum_frame[128];
    memset(csum_frame, 0, sizeof(csum_frame));
    csum_frame[0] = 0x4DU;
    csum_frame[1] = 0x43U;
    CHECK_ASSERT(bof3_memcard_frame_checksum(csum_frame) == (0x4DU ^ 0x43U));
    uint8_t slot_in[BOF3_MEMCARD_SLOT_BYTES];
    uint8_t slot_out[BOF3_MEMCARD_SLOT_BYTES];
    memset(slot_in, 0x33U, sizeof(slot_in));
    CHECK_ASSERT(bof3_memcard_write_slot(cv, 0U, make_str("BISLUS-00422ONE"), slot_in) == BOF3_STATUS_OK);
    bof3_memcard_slot_info_t slinfo;
    memset(&slinfo, 0, sizeof(slinfo));
    slinfo.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(slinfo));
    CHECK_ASSERT(bof3_memcard_read_slot_info((bof3_bytes_view_t){card, BOF3_MEMCARD_IMAGE_BYTES}, 0U, &slinfo) ==
                 BOF3_STATUS_OK);
    CHECK_ASSERT(slinfo.state == BOF3_MEMCARD_SLOT_IN_USE_FIRST);
    CHECK_ASSERT(bof3_memcard_read_slot((bof3_bytes_view_t){card, BOF3_MEMCARD_IMAGE_BYTES}, 0U, slot_out) ==
                 BOF3_STATUS_OK);
    CHECK_ASSERT(memcmp(slot_in, slot_out, sizeof(slot_in)) == 0);
    CHECK_ASSERT(bof3_memcard_delete_save(cv, make_str("BISLUS-00422ONE")) == BOF3_STATUS_OK);

    uint8_t multi[10000];
    memset(multi, 0x5AU, sizeof(multi));
    CHECK_ASSERT(bof3_memcard_write_save(cv, make_str("BISLUS-00422TEST"), (bof3_bytes_view_t){multi, sizeof(multi)}) ==
                 BOF3_STATUS_OK);
    bof3_memcard_save_entry_t entries[15];
    size_t save_count = 0U;
    CHECK_ASSERT(bof3_memcard_list_saves((bof3_bytes_view_t){card, BOF3_MEMCARD_IMAGE_BYTES}, entries, 15U,
                                         &save_count) == BOF3_STATUS_OK);
    CHECK_ASSERT(save_count == 1U && entries[0].block_count == 2U);

    uint8_t readback[16384];
    size_t req = 0U;
    bof3_mut_bytes_view_t rv = {readback, sizeof(readback)};
    CHECK_ASSERT(bof3_memcard_read_save((bof3_bytes_view_t){card, BOF3_MEMCARD_IMAGE_BYTES},
                                        make_str("BISLUS-00422TEST"), rv, &req) == BOF3_STATUS_OK);
    CHECK_ASSERT(req == 16384U && memcmp(readback, multi, sizeof(multi)) == 0 && readback[sizeof(multi)] == 0U);
    CHECK_ASSERT(bof3_memcard_delete_save(cv, make_str("BISLUS-00422TEST")) == BOF3_STATUS_OK);
    free(card);

    bof3_text_options_t topts;
    memset(&topts, 0, sizeof(topts));
    topts.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(topts));
    topts.encoding = BOF3_TEXT_ENCODING_SAVE_TITLE;
    uint8_t raw[64];
    uint8_t utf8[64];
    size_t rlen = 0U;
    size_t ulen = 0U;
    bof3_mut_bytes_view_t rawv = {raw, sizeof(raw)};
    bof3_mut_bytes_view_t utfv = {utf8, sizeof(utf8)};
    CHECK_ASSERT(bof3_text_encode_bytes(&topts, make_str("Ryu LV5"), rawv, &rlen) == BOF3_STATUS_OK);
    CHECK_ASSERT(bof3_text_decode_utf8(&topts, (bof3_bytes_view_t){raw, rlen}, utfv, &ulen) == BOF3_STATUS_OK);
    CHECK_ASSERT(ulen == 7U && memcmp(utf8, "Ryu LV5", 7U) == 0);

    topts.encoding = BOF3_TEXT_ENCODING_MESSAGE;
    topts.flags = BOF3_TEXT_FLAG_PRESERVE_RAW_OPCODES;
    CHECK_ASSERT(bof3_text_encode_bytes(&topts, make_str("Hi{op:05:02}!"), rawv, &rlen) == BOF3_STATUS_OK);
    CHECK_ASSERT(bof3_text_decode_utf8(&topts, (bof3_bytes_view_t){raw, rlen}, utfv, &ulen) == BOF3_STATUS_OK);
    CHECK_ASSERT(ulen == 13U && memcmp(utf8, "Hi{op:05:02}!", 13U) == 0);

    const uint8_t tbl[5] = {0x02U, 0x00U, (uint8_t)'H', (uint8_t)'i', 0x00U};
    bof3_text_table_info_t tinfo;
    memset(&tinfo, 0, sizeof(tinfo));
    tinfo.header = bof3_abi_header_init(BOF3_LEGACY_PSX_ABI_VERSION, (uint32_t)sizeof(tinfo));
    CHECK_ASSERT(bof3_text_table_inspect((bof3_bytes_view_t){tbl, sizeof(tbl)}, BOF3_TEXT_ENCODING_MESSAGE, &tinfo) ==
                 BOF3_STATUS_OK);
    CHECK_ASSERT(tinfo.section_count == 1U && tinfo.entry_count == 1U);
    CHECK_ASSERT(bof3_text_table_read_entry((bof3_bytes_view_t){tbl, sizeof(tbl)}, BOF3_TEXT_ENCODING_MESSAGE, 0U, rawv,
                                            &rlen) == BOF3_STATUS_OK);
    CHECK_ASSERT(rlen == 3U && raw[0] == (uint8_t)'H' && raw[1] == (uint8_t)'i');
}

int main(void) {
    CHECK_ASSERT(bof3_legacy_psx_abi_version() == BOF3_LEGACY_PSX_ABI_VERSION);
    test_cdrom();
    test_emi_lz77_lzss();
    test_tim_and_clut();
    test_audio();
    test_memcard_and_text();
    printf("BOF3_CODECS_PSX_C11_OK version=%u.%u.%u\n", bof3_abi_version_major(bof3_legacy_psx_abi_version()),
           bof3_abi_version_minor(bof3_legacy_psx_abi_version()),
           bof3_abi_version_patch(bof3_legacy_psx_abi_version()));
    return 0;
}
